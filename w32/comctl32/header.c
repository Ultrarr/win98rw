/* COMCTL32.DLL for win98rw: the header control (SysHeader32), alone or
 * on top of a report list view.
 *
 * Items with text, width, format (left, right, centre), an image and an
 * lParam. Buttons (HDS_BUTTONS) press and send HDN_ITEMCLICK; dragging a
 * divider sends HDN_BEGINTRACK, HDN_TRACK while moving and HDN_ENDTRACK
 * (a non-zero answer to BEGINTRACK refuses), and every width change sends
 * HDN_ITEMCHANGING / HDN_ITEMCHANGED. HDM_LAYOUT gives the height from the
 * font. Item order is the index order (HDM_ORDERTOINDEX is the identity).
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
    int n, cap;
    HFONT font;
    HIMAGELIST il;
    int press, track, trackx, trackcx, scroll;     /* scroll: x offset (list view) */
    int pressed_in;
};

#define GRIP 3

static int item_left(struct hdr *d, int i)
{
    int x = -d->scroll;
    for (int k = 0; k < i && k < d->n; k++)
        x += d->it[k].cx;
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

/* hit: item index, *div set when on the right divider of that item */
static int hit(HWND h, struct hdr *d, int x, int y, int *div)
{
    *div = 0;
    int left = -d->scroll;
    for (int i = 0; i < d->n; i++) {
        int right = left + d->it[i].cx;
        if (x >= right - GRIP && x <= right + GRIP) {
            /* a divider: the last of several zero-width items at one place */
            int j = i;
            while (j + 1 < d->n && d->it[j + 1].cx == 0)
                j++;
            *div = 1;
            return j;
        }
        if (x >= left && x < right)
            return i;
        left = right;
    }
    return -1;
}

static int height(HWND h, struct hdr *d)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, d->font ? d->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return tm.tmHeight + 6;
}

static void paint(HWND h, struct hdr *d, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HGDIOBJ of = SelectObject(dc, d->font ? d->font : cc_font());
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    int x = -d->scroll;
    for (int i = 0; i < d->n; i++) {
        struct hitem *it = &d->it[i];
        RECT r = { x, 0, x + it->cx, c.bottom };
        x += it->cx;
        if (r.right <= r.left)
            continue;
        FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
        int down = d->press == i && d->pressed_in;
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
        if (it->fmt & HDF_OWNERDRAW) {
            DRAWITEMSTRUCT di;
            memset(&di, 0, sizeof di);
            di.CtlType = ODT_HEADER;
            di.CtlID = GetDlgCtrlID(h);
            di.itemID = i;
            di.itemAction = ODA_DRAWENTIRE;
            di.itemState = down ? ODS_SELECTED : 0;
            di.hwndItem = h;
            di.hDC = dc;
            di.rcItem = r;
            di.itemData = it->lp;
            SendMessageA(GetParent(h), WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        } else if (it->text) {
            UINT al = (it->fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT
                    : (it->fmt & HDF_JUSTIFYMASK) == HDF_CENTER ? DT_CENTER : DT_LEFT;
            cc_text(dc, it->text, &r, al | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, 0);
        }
    }
    if (x < c.right) {      /* the empty part to the right */
        RECT r = { x, 0, c.right, c.bottom };
        FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
        DrawEdge(dc, &r, EDGE_RAISED, BF_RECT | BF_SOFT);
    }
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

static LRESULT hnotify(HWND h, UINT code, int i, int button, HDITEMA *item)
{
    NMHEADERA n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.iButton = button;
    n.pitem = item;
    return cc_notify(h, code, &n.hdr);
}

static void set_item(struct hdr *d, struct hitem *it, const HDITEMA *hi)
{
    if (hi->mask & HDI_WIDTH)
        it->cx = imax(0, hi->cxy);
    if (hi->mask & HDI_TEXT) {
        mem_free(it->text);
        it->text = cc_strdup(hi->pszText);
    }
    if (hi->mask & HDI_FORMAT)
        it->fmt = hi->fmt;
    if (hi->mask & HDI_LPARAM)
        it->lp = hi->lParam;
    if (hi->mask & HDI_IMAGE)
        it->image = hi->iImage;
    if (hi->mask & HDI_BITMAP)
        it->bm = hi->hbm;
}

static int change_width(HWND h, struct hdr *d, int i, int cx)
{
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    hi.mask = HDI_WIDTH;
    hi.cxy = imax(0, cx);
    if (hnotify(h, HDN_ITEMCHANGINGA, i, 0, &hi))
        return 0;
    d->it[i].cx = hi.cxy;
    InvalidateRect(h, NULL, TRUE);
    hnotify(h, HDN_ITEMCHANGEDA, i, 0, &hi);
    return 1;
}

LRESULT WINAPI header_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct hdr *d = DATA(h);
    if (!d && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        d = mem_alloc(sizeof *d);
        if (!d)
            return FALSE;
        d->press = d->track = -1;
        SET_DATA(h, d);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        for (int i = 0; i < d->n; i++)
            mem_free(d->it[i].text);
        mem_free(d->it);
        mem_free(d);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, d, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        d->font = (HFONT)wp;
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)d->font;
    case WM_SETCURSOR: {
        POINT p;
        int div;
        GetCursorPos(&p);
        ScreenToClient(h, &p);
        if (d->track >= 0 || (hit(h, d, p.x, p.y, &div) >= 0 && div)) {
            SetCursor(LoadCursorA(NULL, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        int x = GET_X_LPARAM_(lp), div, i = hit(h, d, x, GET_Y_LPARAM_(lp), &div);
        if (i < 0)
            return 0;
        if (div) {
            if (m == WM_LBUTTONDBLCLK) {
                hnotify(h, HDN_DIVIDERDBLCLICKA, i, 0, NULL);
                return 0;
            }
            HDITEMA hi;
            memset(&hi, 0, sizeof hi);
            hi.mask = HDI_WIDTH;
            hi.cxy = d->it[i].cx;
            if (hnotify(h, HDN_BEGINTRACKA, i, 0, &hi))
                return 0;
            d->track = i;
            d->trackx = x;
            d->trackcx = d->it[i].cx;
            SetCapture(h);
        } else if (GetWindowLongA(h, GWL_STYLE) & HDS_BUTTONS) {
            d->press = i;
            d->pressed_in = 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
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
            if (!hnotify(h, HDN_TRACKA, d->track, 0, &hi))
                change_width(h, d, d->track, cx);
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
            hnotify(h, HDN_ENDTRACKA, i, 0, &hi);
        } else if (d->press >= 0) {
            int i = d->press, in = d->pressed_in;
            d->press = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            if (in)
                hnotify(h, HDN_ITEMCLICKA, i, 0, NULL);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != h && (d->track >= 0 || d->press >= 0)) {
            d->track = d->press = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_USER + 300:     /* ours (list view): horizontal scroll offset */
        d->scroll = (int)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;

    case HDM_GETITEMCOUNT:
        return d->n;
    case HDM_INSERTITEMA: {
        const HDITEMA *hi = (const HDITEMA *)lp;
        if (!hi)
            return -1;
        if (d->n == d->cap) {
            int nc = d->cap ? d->cap * 2 : 8;
            struct hitem *ni = mem_alloc(nc * sizeof *ni);
            if (!ni)
                return -1;
            if (d->it)
                memcpy(ni, d->it, d->n * sizeof *ni);
            mem_free(d->it);
            d->it = ni;
            d->cap = nc;
        }
        int i = (int)wp;
        if (i < 0 || i > d->n)
            i = d->n;
        memmove(&d->it[i + 1], &d->it[i], (d->n - i) * sizeof *d->it);
        memset(&d->it[i], 0, sizeof *d->it);
        d->it[i].image = -1;
        set_item(d, &d->it[i], hi);
        d->n++;
        InvalidateRect(h, NULL, TRUE);
        return i;
    }
    case HDM_DELETEITEM: {
        int i = (int)wp;
        if (i < 0 || i >= d->n)
            return FALSE;
        mem_free(d->it[i].text);
        memmove(&d->it[i], &d->it[i + 1], (d->n - i - 1) * sizeof *d->it);
        d->n--;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case HDM_GETITEMA: {
        HDITEMA *hi = (HDITEMA *)lp;
        if (!hi || (int)wp < 0 || (int)wp >= d->n)
            return FALSE;
        struct hitem *it = &d->it[wp];
        if (hi->mask & HDI_WIDTH)
            hi->cxy = it->cx;
        if ((hi->mask & HDI_TEXT) && hi->pszText && hi->cchTextMax > 0)
            strncpy_(hi->pszText, it->text ? it->text : "", (unsigned)hi->cchTextMax);
        if (hi->mask & HDI_FORMAT)
            hi->fmt = it->fmt;
        if (hi->mask & HDI_LPARAM)
            hi->lParam = it->lp;
        if (hi->mask & HDI_IMAGE)
            hi->iImage = it->image;
        if (hi->mask & HDI_BITMAP)
            hi->hbm = it->bm;
        if (hi->mask & HDI_ORDER)
            hi->iOrder = (int)wp;
        return TRUE;
    }
    case HDM_SETITEMA: {
        const HDITEMA *hi = (const HDITEMA *)lp;
        if (!hi || (int)wp < 0 || (int)wp >= d->n)
            return FALSE;
        HDITEMA copy = *hi;
        if (hnotify(h, HDN_ITEMCHANGINGA, (int)wp, 0, &copy))
            return FALSE;
        set_item(d, &d->it[wp], hi);
        InvalidateRect(h, NULL, TRUE);
        hnotify(h, HDN_ITEMCHANGEDA, (int)wp, 0, &copy);
        return TRUE;
    }
    case HDM_LAYOUT: {
        HDLAYOUT *l = (HDLAYOUT *)lp;
        if (!l || !l->prc || !l->pwpos)
            return FALSE;
        int ht = (GetWindowLongA(h, GWL_STYLE) & HDS_HIDDEN) ? 0 : height(h, d);
        l->pwpos->hwnd = h;
        l->pwpos->hwndInsertAfter = NULL;
        l->pwpos->x = l->prc->left;
        l->pwpos->y = l->prc->top;
        l->pwpos->cx = l->prc->right - l->prc->left;
        l->pwpos->cy = ht;
        l->pwpos->flags = ht ? SWP_NOZORDER : SWP_NOZORDER | SWP_HIDEWINDOW;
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
        int div;
        RECT c;
        GetClientRect(h, &c);
        hi->iItem = hit(h, d, hi->pt.x, hi->pt.y, &div);
        if (hi->pt.y < 0)
            hi->flags = HHT_ABOVE;
        else if (hi->pt.y >= c.bottom)
            hi->flags = HHT_BELOW;
        else if (hi->iItem < 0)
            hi->flags = HHT_NOWHERE;
        else
            hi->flags = div ? HHT_ONDIVIDER : HHT_ONHEADER;
        return hi->iItem;
    }
    case HDM_SETIMAGELIST: {
        HIMAGELIST o = d->il;
        d->il = (HIMAGELIST)lp;
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case HDM_GETIMAGELIST:
        return (LRESULT)d->il;
    case HDM_ORDERTOINDEX:
        return wp;
    case HDM_GETORDERARRAY:
        if (!lp || (int)wp < d->n)
            return FALSE;
        for (int i = 0; i < d->n; i++)
            ((int *)lp)[i] = i;
        return TRUE;
    case HDM_SETORDERARRAY:
    case HDM_CREATEDRAGIMAGE:
    case HDM_SETHOTDIVIDER:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
