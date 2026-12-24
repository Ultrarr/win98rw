/* COMCTL32.DLL for win98rw: the list view (SysListView32).
 *
 * Four views of one list of items: large icons over up to two lines of
 * text, small icons, list (columns of rows, scrolled sideways) and report
 * (rows with sub-items under a SysHeader32). The sizes, the order of the
 * notifications and what each message answers were measured on Windows 98
 * SE; docs/testing/win32.md ("Common controls") has the rules, and
 * tests/guitest/listview.c compares them.
 *
 * - The icon views keep a position per item, in coordinates that do not
 *   move with scrolling; the origin (ox, oy) is what is scrolled to. An
 *   item gets its position when one is first needed: the first free slot.
 * - Layout is lazy: a change marks the list, and settle() places items and
 *   sets the scroll bars before the next paint or question. Filling a list
 *   costs nothing per item but its text.
 * - An LVS_OWNERDATA list keeps one byte of state per item, no more.
 * - Every notification may change or destroy the list. listview_proc
 *   counts its own depth, and the data is freed only by the outermost
 *   call; an index is checked again after a notification.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"
#include <stddef.h>

#define CB_TEXT ((char *)1)         /* LPSTR_TEXTCALLBACK, as stored */
#define UNPLACED (-0x7FFFFFFF - 1)  /* x of an item without a position */
#define TEXT_MAX 260
#ifndef LVFI_SUBSTRING
#define LVFI_SUBSTRING 4            /* the same as LVFI_PARTIAL */
#endif
#define SEL LVIS_SELECTED
#define FOC LVIS_FOCUSED

struct lvsub {
    char *text;                     /* own copy, CB_TEXT or NULL (not set) */
    int image;
    UINT state;                     /* kept, and never shown */
};
struct lvitem {
    char *text;
    struct lvsub *sub;              /* sub-items 1..nsub */
    LPARAM lp;
    UINT state;
    int image, indent;
    int x, y;                       /* the icon views' position */
    short nsub;
    short tw;                       /* text width in one line, -1: not measured */
    short ww, wh;                   /* and wrapped for the icon view, with all its lines */
};
struct col {
    int fmt, sub, x, w;             /* x: from the left of the first column shown */
};
/* The slots of the icon views: their size, how many in a line, and
 * whether a line goes down. */
struct grid {
    int sx, sy, n, down;
};

struct lv {
    HWND h, hdr, edit, tip;
    DWORD style, exs;
    int type;                       /* LVS_ICON ... LVS_LIST */
    struct lvitem *it;              /* or, for LVS_OWNERDATA: */
    unsigned char *od;              /* the low four state bits */
    int n, cap, selcount, focus, mark, hot;
    int hadfocus;                   /* there was a focused item before the change */
    struct col *col;
    int ncol, colcap, coldirty, totw;
    int hdrpos;                     /* what the header is scrolled by */
    HIMAGELIST il[3];               /* LVSIL_NORMAL, LVSIL_SMALL, LVSIL_STATE */
    int lx, ly, sx, sy, stx, sty;   /* their picture sizes, 0 without a list */
    HFONT font;
    COLORREF bk, fg, textbk;
    HCURSOR hotcur;
    HBITMAP bkbmp;                  /* LVM_SETBKIMAGE */
    DWORD hover;
    UINT cbmask;
    int spx, spy;                   /* LVM_SETICONSPACING, 0: by the picture */
    int colw, colset;               /* small icon and list column; set by the program */
    int texth, rowh, measured;
    RECT items;                     /* icon views: what items_rect() found, */
    int items_ok;                   /* and nothing changed since */
    int hdrh, gap;                  /* where the rows of a report start; what of it is not the header */
    int top, hpos;                  /* report: first row, pixels sideways; list: first column */
    int ox, oy;                     /* icon views: origin */
    struct grid from;               /* the slots of the last icon view, */
    int fromdx, fromtype;           /* where the icon is in one, and that view */
    RECT vr;                        /* icon views: what the items take, in their coordinates */
    int dirty;                      /* settle() has work */
    int rearrange, unplaced, widest; /* what of it: arrange, place items, measure the list column */
    int follow;                     /* the origin may move to the items */
    int settling, noredraw, unicode, tracking;
    SCROLLINFO bar[2];              /* what SB_HORZ and SB_VERT were set to */
    int edit_item, ending;
    char *edit_text;                /* the label as the edit began */
    int busy, dead;
};

static int imod(int a, int b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }
static int rnd(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
static int ownerdata(struct lv *v) { return (v->style & LVS_OWNERDATA) != 0; }
static int icons(struct lv *v) { return v->type == LVS_ICON || v->type == LVS_SMALLICON; }

/* ---------------------------------------------------- notifications */

static LRESULT lvnotify(struct lv *v, UINT code, int i, int sub, UINT newst, UINT oldst, UINT changed, LPARAM lp)
{
    NMLISTVIEW n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.iSubItem = sub;
    n.uNewState = newst;
    n.uOldState = oldst;
    n.uChanged = changed;
    n.lParam = lp;
    return v->dead ? 0 : cc_notify(v->h, code, &n.hdr);
}

/* A notification with an LVITEM. The parent that asked for Unicode
 * (WM_NOTIFYFORMAT) gets its text so, and gives it so. */
static LRESULT dispnotify(struct lv *v, UINT code, NMLVDISPINFOA *d)
{
    static const UINT wide[][2] = { { LVN_GETDISPINFOA, LVN_GETDISPINFOW }, { LVN_SETDISPINFOA, LVN_SETDISPINFOW },
        { LVN_BEGINLABELEDITA, LVN_BEGINLABELEDITW }, { LVN_ENDLABELEDITA, LVN_ENDLABELEDITW } };
    if (v->dead)
        return 0;
    if (!v->unicode) {
        LRESULT r = cc_notify(v->h, code, &d->hdr);
        /* a parent may answer in Unicode by changing the code */
        if (code == LVN_GETDISPINFOA && d->hdr.code == LVN_GETDISPINFOW && (d->item.mask & LVIF_TEXT) && d->item.pszText && d->item.pszText != LPSTR_TEXTCALLBACKA) {
            char a[TEXT_MAX];
            a[0] = 0;
            WideCharToMultiByte(CP_ACP, 0, (WCHAR *)d->item.pszText, -1, a, sizeof a, NULL, NULL);
            strncpy_(d->item.pszText, a, d->item.cchTextMax);
        }
        return r;
    }
    for (int k = 0; k < 4; k++)
        if (wide[k][0] == code)
            code = wide[k][1];
    WCHAR w[TEXT_MAX];
    char *text = d->item.pszText;
    int has = (d->item.mask & LVIF_TEXT) && text;
    w[0] = 0;
    if (has) {
        MultiByteToWideChar(CP_ACP, 0, text, -1, w, TEXT_MAX);
        d->item.pszText = (char *)w;
    }
    LRESULT r = cc_notify(v->h, code, &d->hdr);
    if (has) {
        WCHAR *got = (WCHAR *)d->item.pszText;
        d->item.pszText = text;
        if (code == LVN_GETDISPINFOW)
            WideCharToMultiByte(CP_ACP, 0, got && got != LPSTR_TEXTCALLBACKW ? got : L"", -1, text, d->item.cchTextMax, NULL, NULL);
    }
    return r;
}

/* ------------------------------------------------------------- items */

static LPARAM item_lp(struct lv *v, int i) { return v->it && i >= 0 && i < v->n ? v->it[i].lp : 0; }
static UINT raw_state(struct lv *v, int i) { return v->od ? v->od[i] : v->it ? v->it[i].state : 0; }

/* Asks the parent for what of item i (sub) it keeps itself. buf takes
 * the text; the answer is in *out. */
static void ask(struct lv *v, int i, int sub, UINT mask, UINT stmask, char *buf, int max, LVITEMA *out)
{
    NMLVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = mask;
    d.item.iItem = i;
    d.item.iSubItem = sub;
    d.item.stateMask = stmask;
    d.item.lParam = item_lp(v, i);
    d.item.iImage = sub ? I_IMAGECALLBACK : 0;
    if (mask & LVIF_TEXT) {
        d.item.pszText = buf;
        d.item.cchTextMax = max;
        buf[0] = 0;
    }
    dispnotify(v, LVN_GETDISPINFOA, &d);
    if ((mask & LVIF_TEXT) && (!d.item.pszText || d.item.pszText == LPSTR_TEXTCALLBACKA))
        d.item.pszText = (char *)"";
    *out = d.item;
}

static const char *stored_text(struct lv *v, int i, int sub)
{
    if (v->od)
        return CB_TEXT;
    struct lvitem *it = &v->it[i];
    if (!sub)
        return it->text ? it->text : "";
    /* a sub-item never set is the parent's, too */
    return sub > 0 && sub <= it->nsub && it->sub[sub - 1].text ? it->sub[sub - 1].text : CB_TEXT;
}
static const char *item_text(struct lv *v, int i, int sub, char *buf)
{
    if (i >= v->n)
        return "";
    const char *t = stored_text(v, i, sub);
    if (t != CB_TEXT)
        return t;
    LVITEMA a;
    ask(v, i, sub, LVIF_TEXT, 0, buf, TEXT_MAX, &a);
    return a.pszText;
}
static UINT item_state(struct lv *v, int i, UINT mask)
{
    UINT s = raw_state(v, i), cb = mask & v->cbmask;
    if (cb) {
        LVITEMA a;
        ask(v, i, 0, LVIF_STATE, cb, NULL, 0, &a);
        s = (s & ~cb) | (a.state & cb);
    }
    return s & mask;
}

static char *set_text(char *old, const char *s)
{
    if (old && old != CB_TEXT)
        mem_free(old);
    return s == LPSTR_TEXTCALLBACKA ? CB_TEXT : cc_strdup(s ? s : "");
}

/* ------------------------------------------------------------- sizes */

static HFONT list_font(struct lv *v) { return v->font ? v->font : cc_font(); }

static int text_width(struct lv *v, const char *s)
{
    if (!s || !*s)
        return 0;
    HDC dc = GetDC(v->h);
    HGDIOBJ o = SelectObject(dc, list_font(v));
    SIZE sz;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, o);
    ReleaseDC(v->h, dc);
    return sz.cx;
}

static int spacing_x(struct lv *v) { return v->spx ? v->spx : GetSystemMetrics(SM_CXICONSPACING) - GetSystemMetrics(SM_CXICON) + v->lx; }
static int spacing_y(struct lv *v) { return v->spy ? v->spy : GetSystemMetrics(SM_CYICONSPACING) - GetSystemMetrics(SM_CYICON) + v->ly; }

/* The label under an icon: wrapped at words a little inside the spacing. */
static void wrapped(struct lv *v, const char *s, int *w, int *h)
{
    RECT r = { 0, 0, imax(spacing_x(v) - 7, 8), 0 };
    HDC dc = GetDC(v->h);
    HGDIOBJ o = SelectObject(dc, list_font(v));
    if (!*s)
        r.right = r.bottom = 0;
    else
        DrawTextA(dc, s, -1, &r, DT_CALCRECT | DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    *w = r.right - r.left;
    *h = imax(r.bottom, v->texth);
    SelectObject(dc, o);
    ReleaseDC(v->h, dc);
}

/* What is seen of a label that is h high: two lines. */
static int two_lines(struct lv *v, int h)
{
    return v->style & LVS_NOLABELWRAP ? h : imin(h, 2 * v->texth + 2);
}

/* Label sizes, kept until the text or the font changes; those of a
 * virtual list are asked for each time. */
static int label_width(struct lv *v, int i)
{
    char b[TEXT_MAX];
    if (i < 0 || i >= v->n)
        return 0;
    if (v->od)
        return text_width(v, item_text(v, i, 0, b));
    if (v->it[i].tw < 0) {
        int w = imin(text_width(v, item_text(v, i, 0, b)), 32767);
        if (i >= v->n)
            return w;
        v->it[i].tw = (short)w;
    }
    return v->it[i].tw;
}
static void icon_label(struct lv *v, int i, int *w, int *h)
{
    char b[TEXT_MAX];
    if (v->style & LVS_NOLABELWRAP) {
        *w = label_width(v, i);
        *h = v->texth;
        return;
    }
    if (v->it && v->it[i].ww >= 0) {
        *w = v->it[i].ww;
        *h = v->it[i].wh;
        return;
    }
    wrapped(v, item_text(v, i, 0, b), w, h);
    *h += 2;
    if (v->it && i < v->n) {
        v->it[i].ww = (short)*w;
        v->it[i].wh = (short)*h;
    }
}
static void forget_sizes(struct lv *v)
{
    v->items_ok = 0;
    if (v->it)
        for (int i = 0; i < v->n; i++)
            v->it[i].tw = v->it[i].ww = -1;
}

/* The font's and the pictures' sizes. */
static void metrics(struct lv *v)
{
    HDC dc = GetDC(v->h);
    HGDIOBJ o = SelectObject(dc, list_font(v));
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(v->h, dc);
    v->texth = tm.tmHeight;
    v->lx = v->ly = v->sx = v->sy = v->stx = v->sty = 0;
    if (v->il[LVSIL_NORMAL])
        ImageList_GetIconSize(v->il[LVSIL_NORMAL], &v->lx, &v->ly);
    if (v->il[LVSIL_SMALL])
        ImageList_GetIconSize(v->il[LVSIL_SMALL], &v->sx, &v->sy);
    if (v->il[LVSIL_STATE])
        ImageList_GetIconSize(v->il[LVSIL_STATE], &v->stx, &v->sty);
    v->rowh = v->measured ? v->measured : imax(v->texth, imax(v->sy, v->sty)) + 1;
    v->items_ok = 0;
}

/* ----------------------------------------------------------- columns */

static int col_width(struct lv *v, int c)
{
    HDITEMA hi;
    hi.mask = HDI_WIDTH;
    hi.cxy = 0;
    if (v->hdr)
        SendMessageA(v->hdr, HDM_GETITEMA, c, (LPARAM)&hi);
    return hi.cxy;
}
static void col_places(struct lv *v)
{
    if (!v->coldirty)
        return;
    v->coldirty = 0;
    v->totw = 0;
    for (int c = 0; c < v->ncol; c++) {
        RECT r = { 0, 0, 0, 0 };
        SendMessageA(v->hdr, HDM_GETITEMRECT, c, (LPARAM)&r);
        v->col[c].x = r.left + v->hdrpos;
        v->col[c].w = r.right - r.left;
        v->totw += v->col[c].w;
    }
}

/* ------------------------------------------------------------ layout */

/* The room for the items and the scroll bars. Windows 98 takes the window's
 * size and either no border at all or, with any kind of edge, two pixels a
 * side: with a border of one pixel (WS_BORDER) or three this is not the
 * client area, and the page of the bars differs from it. */
static void full_client(struct lv *v, int *w, int *h)
{
    RECT r;
    int edge = GetWindowLongA(v->h, GWL_EXSTYLE) & (WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE);
    GetWindowRect(v->h, &r);
    *w = imax(0, r.right - r.left - (edge ? 2 * GetSystemMetrics(SM_CXEDGE) : 0));
    *h = imax(0, r.bottom - r.top - (edge ? 2 * GetSystemMetrics(SM_CYEDGE) : 0));
}

static void change_all(struct lv *v)
{
    v->items_ok = 0;
    if (!v->noredraw)
        InvalidateRect(v->h, NULL, TRUE);
}

/* Something of the layout is out of date: the next paint, which this
 * makes sure there is, or the next question sees to it. */
static void touch(struct lv *v)
{
    if (!v->dirty && !v->noredraw) {
        RECT r = { 0, 0, 1, 1 };
        InvalidateRect(v->h, &r, FALSE);
    }
    v->dirty = 1;
    v->items_ok = 0;
}

/* The width of a list view column: its widest text. */
static void measure_columns(struct lv *v)
{
    v->widest = 0;
    if (v->colset || !v->n || v->od)    /* a virtual list is not asked */
        return;
    int w = 0;
    for (int i = 0; i < v->n; i++)
        w = imax(w, label_width(v, i));
    if (w)
        v->colw = w + 12 + v->sx + v->stx;
}

static void widest(struct lv *v)
{
    if (v->widest && v->type == LVS_LIST)
        measure_columns(v);
}

/* Rows of a list view column. The place of its scroll bar is always
 * left free, so that the bar coming does not move the items. */
static int list_rows(struct lv *v)
{
    int w, h;
    full_client(v, &w, &h);
    if (v->style & LVS_NOSCROLL)
        return 1;
    return imax(1, (h - GetSystemMetrics(SM_CYHSCROLL)) / v->rowh);
}

/* Whole rows of the report view. */
static int report_rows(struct lv *v)
{
    RECT c;
    GetClientRect(v->h, &c);
    return imax(0, (c.bottom - v->hdrh) / v->rowh);
}

/* The icon views' grid: slots across, or down with LVS_ALIGNLEFT. */
static struct grid grid(struct lv *v)
{
    struct grid g;
    RECT c;
    int w, h;
    GetClientRect(v->h, &c);
    if (v->od) {                    /* a virtual list has as many with a bar */
        full_client(v, &w, &h);
        SetRect(&c, 0, 0, w, h);
    }
    g.sx = imax(1, v->type == LVS_ICON ? spacing_x(v) : v->colw);
    g.sy = imax(1, v->type == LVS_ICON ? spacing_y(v) : v->rowh);
    g.down = (v->style & LVS_ALIGNMASK) == LVS_ALIGNLEFT;
    g.n = imax(1, g.down ? c.bottom / g.sy : c.right / g.sx);
    return g;
}
static int icon_dx(struct lv *v)
{
    return v->type == LVS_ICON ? (GetSystemMetrics(SM_CXICONSPACING) - GetSystemMetrics(SM_CXICON)) / 2 : 0;
}
static void slot_pos(struct lv *v, const struct grid *g, int s, int *x, int *y)
{
    int c = g->down ? s / g->n : s % g->n, r = g->down ? s % g->n : s / g->n;
    *x = c * g->sx + icon_dx(v);
    *y = r * g->sy + (v->type == LVS_ICON ? 2 : 0);
}
static int slot_of(const struct grid *g, int x, int y)
{
    int c = imod(x, g->sx), r = imod(y, g->sy);
    return g->down ? imax(c, 0) * g->n + imax(0, imin(r, g->n - 1)) : imax(r, 0) * g->n + imax(0, imin(c, g->n - 1));
}

/* Item i's position in the icon views; a virtual list's is its slot. */
static void icon_pos(struct lv *v, int i, int *x, int *y)
{
    if (v->it && i >= 0 && i < v->n) {
        *x = v->it[i].x;
        *y = v->it[i].y;
    } else {
        struct grid g = grid(v);
        slot_pos(v, &g, imax(i, 0), x, y);
    }
}

/* The slots an item covers, in a map of taken ones. A label counts once
 * it was measured, one that is not wrapped always. */
static void take(struct lv *v, const struct grid *g, unsigned char *map, int slots, const struct lvitem *it)
{
    RECT r = { it->x, it->y, it->x + v->sx + 1, it->y + v->rowh };
    if (v->type == LVS_ICON) {
        SetRect(&r, it->x - 8, it->y - 2, it->x + imax(v->lx, 1) + 8, it->y + v->ly + 2);
        int one = v->style & LVS_NOLABELWRAP, w = one ? it->tw : it->ww;
        if (w >= 0) {
            int mid = it->x + v->lx / 2;
            r.left = imin(r.left, mid - w / 2 - 2);
            r.right = imax(r.right, mid + w / 2 + 2);
            r.bottom += 2 + (one ? v->texth : two_lines(v, it->wh));
        }
    } else if (it->tw >= 0) {
        r.right = it->x + v->sx + it->tw + 4;
    }
    int across = g->down ? 0x7FFFFFFF : g->n, down = g->down ? g->n : 0x7FFFFFFF;
    int c1 = imin(imod(r.right - 1, g->sx), across - 1), r1 = imin(imod(r.bottom - 1, g->sy), down - 1);
    for (int c = imax(0, imod(r.left, g->sx)); c <= c1; c++)
        for (int y = imax(0, imod(r.top, g->sy)); y <= r1; y++) {
            unsigned s = g->down ? (unsigned)c * g->n + y : (unsigned)y * g->n + c;
            if (s < (unsigned)slots)
                map[s] = 1;
            else
                break;
        }
}

/* A merge sort of indices: equal ones keep their order. */
static void sort(int *a, int *tmp, int n, int (*less)(int, int, void *), void *arg)
{
    if (n < 2)
        return;
    int m = n / 2, i = 0, j = m, k = 0;
    sort(a, tmp, m, less, arg);
    sort(a + m, tmp, n - m, less, arg);
    memcpy(tmp, a, n * sizeof *a);
    while (i < m && j < n)
        a[k++] = less(tmp[j], tmp[i], arg) ? tmp[j++] : tmp[i++];
    while (i < m)
        a[k++] = tmp[i++];
    while (j < n)
        a[k++] = tmp[j++];
}
struct by_slot {
    struct lv *v;
    struct grid g;
};
static int slot_less(int a, int b, void *arg)
{
    struct by_slot *s = arg;
    struct lvitem *p = &s->v->it[a], *q = &s->v->it[b];
    int i = slot_of(&s->g, p->x, p->y), j = slot_of(&s->g, q->x, q->y);
    if (i != j)
        return i < j;
    return s->g.down ? p->y < q->y : p->x < q->x;
}

/* Gives a position to every item without one; first, when asked for,
 * moves the others to the first slots in the order they are in. */
static void place_items(struct lv *v)
{
    int arrange = v->rearrange, changed = 0, one_line = v->type == LVS_ICON && v->style & LVS_NOLABELWRAP;
    if (!v->it || !(arrange || v->unplaced)) {
        v->rearrange = 0;
        if (arrange)
            change_all(v);
        return;
    }
    v->rearrange = v->unplaced = 0;
    struct by_slot by = { v, grid(v) };
    int slots = 4 * v->n + 256, next = 0;
    unsigned char *map = mem_alloc(slots);
    int *order = mem_alloc(2 * v->n * sizeof *order), k = 0;
    if (!map || !order) {
        mem_free(map);
        mem_free(order);
        return;
    }
    for (int i = 0; i < v->n; i++)
        if (v->it[i].x != UNPLACED) {
            if (arrange)
                order[k++] = i;
            else
                take(v, &by.g, map, slots, &v->it[i]);
        }
    sort(order, order + v->n, k, slot_less, &by);
    for (int i = 0; i < v->n; i++)
        if (v->it[i].x == UNPLACED)
            order[k++] = i;
    for (int i = 0; i < k; i++) {
        struct lvitem *it = &v->it[order[i]];
        int x, y;
        while (next < slots && map[next])
            next++;
        slot_pos(v, &by.g, next, &x, &y);
        changed |= it->x != x || it->y != y;
        it->x = x;
        it->y = y;
        if (one_line)
            label_width(v, order[i]);
        if (!arrange && next < slots)
            take(v, &by.g, map, slots, it);
        next++;
    }
    mem_free(map);
    mem_free(order);
    if (changed)
        change_all(v);
}

/* The parts of an item, in client coordinates. */
struct parts {
    RECT bounds, icon, label, sel;
    int state;                      /* width of the state image, left of the icon */
    int hidden;                     /* height of the label's lines that are not shown */
};
static void parts_at(struct lv *v, int i, int indent, struct parts *p)
{
    int x, y, real = i >= 0 && i < v->n;
    p->hidden = 0;
    p->state = v->stx && (!icons(v) || (real && !v->od && (v->it[i].state & LVIS_STATEIMAGEMASK))) ? v->stx : 0;
    if (v->type == LVS_REPORT) {
        col_places(v);
        int left = v->ncol ? v->col[0].x - v->hpos : -v->hpos, w = v->ncol ? v->col[0].w : 0;
        y = v->hdrh + (i - v->top) * v->rowh;
        x = left + 2 + p->state + indent * v->sx;
        SetRect(&p->bounds, -v->hpos, y, v->totw - v->hpos, y + v->rowh);
        SetRect(&p->icon, x, y, x + v->sx, y + v->rowh);
        SetRect(&p->label, x + v->sx, y, imax(left + w, x + v->sx), y + v->rowh);
        p->sel = p->bounds;
        if (!(v->exs & LVS_EX_FULLROWSELECT)) {
            p->sel.left = x;
            /* the text's width, or without one the column's */
            int tw = label_width(v, i);
            p->sel.right = tw ? imin(p->label.right, p->label.left + tw + 8) : p->label.right;
        }
        return;
    }
    if (v->type == LVS_LIST) {
        int rows = list_rows(v), c = i >= 0 ? i / rows : 0;
        widest(v);
        x = (c - v->top) * v->colw + p->state;
        y = (i - c * rows) * v->rowh;
        SetRect(&p->icon, x, y, x + v->sx, y + v->rowh);
        SetRect(&p->label, x + v->sx, y, imax(x + v->sx, x - p->state + v->colw), y + v->rowh);
    } else {
        icon_pos(v, i, &x, &y);
        x -= v->ox;
        y -= v->oy;
        if (v->type == LVS_SMALLICON) {
            SetRect(&p->icon, x, y, x + v->sx, y + v->rowh);
            SetRect(&p->label, x + v->sx, y, x + v->sx + label_width(v, i) + 4, y + v->rowh);
        } else {
            int w = 0, h = 0;
            if (real)
                icon_label(v, i, &w, &h);
            SetRect(&p->icon, x - 8, y - 2, x + v->lx + 8, y + v->ly + 2);
            p->label.left = x + v->lx / 2 - (w + 4) / 2;
            p->label.right = p->label.left + w + 4;
            p->label.top = p->icon.bottom + 2;
            p->label.bottom = p->label.top + two_lines(v, h);
            p->hidden = h - two_lines(v, h);
        }
    }
    UnionRect(&p->bounds, &p->icon, &p->label);
    p->sel = p->bounds;
    p->bounds.left -= p->state;
}
static void item_parts(struct lv *v, int i, struct parts *p)
{
    int indent = v->it && i >= 0 && i < v->n ? v->it[i].indent : 0;
    if (v->od && v->type == LVS_REPORT) {   /* the parent knows, also of items there are none of */
        LVITEMA a;
        ask(v, i, 0, LVIF_INDENT, 0, NULL, 0, &a);
        indent = a.iIndent;
    }
    parts_at(v, i, indent, p);
}

/* What item i takes in an icon view, as if it was not scrolled, from the
 * sizes that are kept: its bounds without a state image beside a large
 * icon, the lines of the label that are not shown, and 2 pixels more to
 * the right and below. 0: its label was not measured yet. */
static inline int item_extent(struct lv *v, int i, RECT *r)
{
    const struct lvitem *it = &v->it[i];
    int one = v->style & LVS_NOLABELWRAP, w = v->type == LVS_ICON && !one ? it->ww : it->tw;
    if (w < 0)
        return 0;
    r->left = it->x;
    r->top = it->y;
    if (v->type == LVS_SMALLICON) {
        r->right = it->x + v->sx + w + 6;
        r->bottom = it->y + v->rowh + 2;
        if (v->stx && (it->state & LVIS_STATEIMAGEMASK))
            r->left -= v->stx;
        return 1;
    }
    int label = it->x + v->lx / 2 - (w + 4) / 2;
    r->left = imin(it->x - 8, label);
    r->top -= 2;
    r->right = imax(it->x + v->lx + 8, label + w + 4) + 2;
    r->bottom = it->y + v->ly + 6 + (one ? v->texth : it->wh);
    return 1;
}

/* What the items of an icon view take, as if it was not scrolled. */
static void items_rect(struct lv *v, RECT *r)
{
    if (v->items_ok) {
        *r = v->items;
        return;
    }
    if (v->od || !v->n) {           /* all the slots; measuring would ask for every text */
        struct grid g = grid(v);
        int lines = (v->n + g.n - 1) / g.n, across = imin(v->n, g.n);
        /* a line is never too long for the window */
        SetRect(r, 0, 0, g.down ? lines * g.sx : 0, (g.down ? across : lines) * g.sy + 2);
        return;
    }
    for (int i = 0; i < v->n; i++) {
        struct parts p;
        RECT q;
        if (item_extent(v, i, &q)) {
            if (!i)
                *r = q;
            r->left = imin(r->left, q.left);
            r->top = imin(r->top, q.top);
            r->right = imax(r->right, q.right);
            r->bottom = imax(r->bottom, q.bottom);
            continue;
        }
        item_parts(v, i, &p);
        if (v->type == LVS_ICON)    /* a state image may stick out */
            p.bounds.left += p.state;
        OffsetRect(&p.bounds, v->ox, v->oy);
        if (!i)
            *r = p.bounds;
        r->left = imin(r->left, (int)p.bounds.left);
        r->top = imin(r->top, (int)p.bounds.top);
        r->right = imax(r->right, (int)p.bounds.right + 2);
        r->bottom = imax(r->bottom, (int)p.bounds.bottom + p.hidden + 2);
    }
    v->items = *r;
    v->items_ok = 1;
}

/* The same with a window of that size at the origin. */
static RECT view_rect(struct lv *v, int w, int h)
{
    RECT r;
    items_rect(v, &r);
    r.left = imin(r.left, v->ox);
    r.top = imin(r.top, v->oy);
    r.right = imax(r.right, v->ox + w);
    r.bottom = imax(r.bottom, v->oy + h);
    return r;
}

/* Shows or hides one scroll bar; most calls change nothing. */
static void set_bar(struct lv *v, int bar, int need, int total, int page, int pos)
{
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, imax(total - 1, 0), (UINT)page, pos, 0 };
    int has = (GetWindowLongA(v->h, GWL_STYLE) & (bar == SB_VERT ? WS_VSCROLL : WS_HSCROLL)) != 0;
    if (!need) {
        if (has) {
            ShowScrollBar(v->h, bar, FALSE);
            v->bar[bar].cbSize = 0;
        }
        return;
    }
    if (has && !memcmp(&v->bar[bar], &si, sizeof si))
        return;
    v->bar[bar] = si;
    SetScrollInfo(v->h, bar, &si, TRUE);
    if (!has)
        ShowScrollBar(v->h, bar, TRUE);
}

static void header_scroll(struct lv *v)
{
    if (v->hdr && v->hdrpos != v->hpos)     /* it draws itself again */
        SendMessageA(v->hdr, WM_USER + 300, v->hdrpos = v->hpos, 0);
}

/* Brings the layout up to date: positions, scroll bars, and what is
 * scrolled to. */
static void settle(struct lv *v)
{
    if (!v->dirty || v->settling || v->dead)
        return;
    int cx = GetSystemMetrics(SM_CXVSCROLL), cy = GetSystemMetrics(SM_CYHSCROLL), w, h;
    int top = v->top, hpos = v->hpos, ox = v->ox, oy = v->oy, show = !(v->style & LVS_NOSCROLL), hb = 0, vb = 0;
    v->settling = 1;
    v->dirty = 0;
    full_client(v, &w, &h);
    switch (v->type) {
    case LVS_REPORT: {
        col_places(v);
        int rows;
        for (;;) {
            rows = imax(0, (h - v->hdrh - (hb ? cy : 0)) / v->rowh);
            vb = v->n > rows;
            if (hb || v->totw <= w - (vb ? cx : 0))
                break;
            hb = 1;
        }
        w -= vb && show ? cx : 0;
        v->top = imax(0, imin(v->top, v->n - rows));
        v->hpos = imax(0, imin(v->hpos, v->totw - w));
        set_bar(v, SB_VERT, vb && show, v->n, rows, v->top);
        set_bar(v, SB_HORZ, hb && show, v->totw, w, v->hpos);
        if (v->hpos != hpos)
            header_scroll(v);
        break;
    }
    case LVS_LIST: {
        widest(v);
        int rows = list_rows(v), cols = (v->n + rows - 1) / rows, page = w / imax(v->colw, 1);
        v->top = imax(0, imin(v->top, cols - imax(page, 1)));
        set_bar(v, SB_VERT, 0, 0, 0, 0);
        set_bar(v, SB_HORZ, cols > imax(page, 1) && show, cols, page, v->top);
        break;
    }
    default: {
        int arranged = v->style & LVS_AUTOARRANGE;
        for (int pass = 0; pass < 2 && !v->dead; pass++) {
            place_items(v);
            if (v->follow && v->n && !v->bar[SB_HORZ].cbSize) {
                /* and so was the first item, unless the second one
                 * needed a scroll bar already */
                struct parts first, second;
                item_parts(v, 0, &first);
                item_parts(v, imin(1, v->n - 1), &second);
                if (v->type == LVS_SMALLICON && second.bounds.right + 2 - first.bounds.left <= w)
                    v->ox = imin(v->ox, (int)first.bounds.left + v->ox);
            }
            v->vr = view_rect(v, 0, 0);
            int tw = v->vr.right - v->vr.left, th = v->vr.bottom - v->vr.top;
            vb = th > h;
            hb = tw > w - (vb ? cx : 0);
            vb = th > h - (hb ? cy : 0);
            int pw = w - (vb && show ? cx : 0), ph = h - (hb && show ? cy : 0), per = grid(v).n;
            /* the range is at least the client area, not the page */
            RECT c;
            DWORD st = GetWindowLongA(v->h, GWL_STYLE);
            GetClientRect(v->h, &c);
            v->vr.right = imax((int)v->vr.right, v->vr.left + c.right + (st & WS_VSCROLL ? cx : 0) - (vb && show ? cx : 0));
            v->vr.bottom = imax((int)v->vr.bottom, v->vr.top + c.bottom + (st & WS_HSCROLL ? cy : 0) - (hb && show ? cy : 0));
            /* with nothing to scroll, all is brought into view */
            v->ox = hb || !v->follow ? imax((int)v->vr.left, imin(v->ox, v->vr.right - pw)) : (int)v->vr.left;
            v->oy = vb || !v->follow ? imax((int)v->vr.top, imin(v->oy, v->vr.bottom - ph)) : (int)v->vr.top;
            set_bar(v, SB_VERT, vb && show, v->vr.bottom - v->vr.top, ph, v->oy - v->vr.top);
            set_bar(v, SB_HORZ, hb && show, v->vr.right - v->vr.left, pw, v->ox - v->vr.left);
            /* a bar that came may leave fewer slots in a line */
            if (!arranged || grid(v).down || grid(v).n == per)
                break;
            v->rearrange = 1;
        }
        v->follow = 0;
    }
    }
    v->settling = 0;
    if (v->top != top || v->hpos != hpos || v->ox != ox || v->oy != oy)
        change_all(v);
}

static void set_header_height(struct lv *v)
{
    int was = v->hdrh;
    v->hdrh = 0;
    if (!v->hdr)
        return;
    if (v->type != LVS_REPORT || (v->style & LVS_NOSCROLL) || !((v->style | GetWindowLongA(v->h, GWL_STYLE)) & WS_VISIBLE)) {
        ShowWindow(v->hdr, SW_HIDE);
    } else {
        RECT c;
        WINDOWPOS wp;
        HDLAYOUT l = { &c, &wp };
        int w, h;
        GetClientRect(v->h, &c);
        full_client(v, &w, &h);     /* as wide as with no bar */
        c.right = w;
        SendMessageA(v->hdr, HDM_LAYOUT, 0, (LPARAM)&l);
        v->hdrh = wp.cy + v->gap;
        SetWindowPos(v->hdr, NULL, wp.x, wp.y, wp.cx, wp.cy, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (was != v->hdrh)
        change_all(v);
}

static void relayout(struct lv *v)
{
    metrics(v);
    set_header_height(v);
    v->widest = 1;
    v->dirty = 1;
    change_all(v);
}

/* The header comes with the first need for one: a report list on the
 * screen, a column, or an extended style. */
static HWND need_header(struct lv *v)
{
    if (v->hdr || v->dead)
        return v->hdr;
    v->hdr = CreateWindowExA(0, WC_HEADERA, NULL,
                             WS_CHILD | HDS_HORZ | HDS_FULLDRAG | HDS_DRAGDROP | (v->style & LVS_NOSORTHEADER ? 0 : HDS_BUTTONS) |
                                 (v->style & LVS_NOCOLUMNHEADER ? HDS_HIDDEN : 0),
                             0, 0, 0, 0, v->h, NULL, cc_inst, NULL);
    if (v->hdr) {
        SendMessageA(v->hdr, HDM_SETUNICODEFORMAT, TRUE, 0);
        if (v->il[LVSIL_SMALL])
            SendMessageA(v->hdr, HDM_SETIMAGELIST, 0, (LPARAM)v->il[LVSIL_SMALL]);
        SendMessageA(v->hdr, WM_SETFONT, (WPARAM)list_font(v), 0);
        set_header_height(v);
    }
    return v->hdr;
}

static void redraw_item(struct lv *v, int i)
{
    struct parts p;
    if (v->noredraw || v->dead || i < 0 || i >= v->n)
        return;
    if (v->type == LVS_REPORT || v->type == LVS_LIST) {
        /* out of sight, or a text not worth measuring for this */
        RECT c;
        GetClientRect(v->h, &c);
        if (v->type == LVS_REPORT) {
            int y = v->hdrh + (i - v->top) * v->rowh;
            RECT r = { 0, y, c.right, y + v->rowh };
            if (i >= v->top && y < c.bottom)
                InvalidateRect(v->h, &r, TRUE);
            return;
        }
    } else if (v->dirty) {
        change_all(v);
        return;
    }
    item_parts(v, i, &p);
    InvalidateRect(v->h, &p.bounds, TRUE);
}
/* The part that shows an item's state. */
static void redraw_state(struct lv *v, int i)
{
    struct parts p;
    if (v->type != LVS_REPORT || (v->exs & LVS_EX_FULLROWSELECT)) {
        redraw_item(v, i);
        return;
    }
    if (v->noredraw || v->dead || i < v->top || i >= v->n || i > v->top + report_rows(v))
        return;
    settle(v);
    if (v->od) {                    /* the indent is not worth a question */
        parts_at(v, i, 0, &p);
        p.sel.right = p.label.right;
    } else
        item_parts(v, i, &p);
    p.sel.left -= p.state;
    InvalidateRect(v->h, &p.sel, TRUE);
}
/* the marked items look different with the focus */
static void redraw_selection(struct lv *v)
{
    RECT c;
    GetClientRect(v->h, &c);
    int from = v->type == LVS_REPORT ? v->top : 0, to = v->type == LVS_REPORT ? imin(v->n, v->top + c.bottom / v->rowh + 1) : v->n;
    for (int i = from; i < to && i < v->n; i++)
        if (raw_state(v, i) & (SEL | FOC))
            redraw_state(v, i);
}

/* ---------------------------------------------------------- scrolling */

/* The items went by (dx, dy). As on Windows 98, what is still seen of them
 * is moved on the screen, and only what came into view is drawn. */
static void scrolled(struct lv *v, int dx, int dy)
{
    RECT c, r;
    if (v->noredraw)
        return;
    GetClientRect(v->h, &c);
    if (v->type == LVS_REPORT)      /* the lines above the first row go sideways only */
        c.top = v->hdrh - (dy ? 0 : v->gap);
    /* not what waits to be painted, an edit control, or the parent's
     * background, which stays */
    if ((dx && dy) || iabs(dx) >= c.right || iabs(dy) >= c.bottom - c.top || v->edit || v->bk == CLR_NONE || GetUpdateRect(v->h, NULL, FALSE)) {
        change_all(v);
        return;
    }
    HDC dc = GetDC(v->h);
    if (GetClipBox(dc, &r) == SIMPLEREGION && r.left <= c.left && r.top <= c.top && r.right >= c.right && r.bottom >= c.bottom) {
        /* all of it is seen: a strip comes into view */
        ScrollDC(dc, dx, dy, &c, &c, NULL, NULL);
        r = c;
        if (dx > 0) r.right = dx;
        if (dx < 0) r.left = r.right + dx;
        if (dy > 0) r.bottom = r.top + dy;
        if (dy < 0) r.top = r.bottom + dy;
        InvalidateRect(v->h, &r, TRUE);
    } else if (ScrollDC(dc, dx, dy, &c, &c, NULL, &r))
        InvalidateRect(v->h, &r, TRUE);
    else
        change_all(v);
    ReleaseDC(v->h, dc);
}

/* Scrolls to a row, column or origin; by_bar: for WM_HSCROLL or WM_VSCROLL. */
static void scroll_view(struct lv *v, int x, int y, int by_bar)
{
    settle(v);
    int ox = v->ox, oy = v->oy, top = v->top, hpos = v->hpos;
    if (icons(v)) {
        int w, h;
        DWORD st = GetWindowLongA(v->h, GWL_STYLE);
        if (x == v->ox && y == v->oy)
            return;
        full_client(v, &w, &h);     /* less the bars: a page, not the client area */
        w -= st & WS_VSCROLL ? GetSystemMetrics(SM_CXVSCROLL) : 0;
        h -= st & WS_HSCROLL ? GetSystemMetrics(SM_CYHSCROLL) : 0;
        /* what is left empty before the first item can be scrolled away,
         * but by the scroll bars it stays in the range */
        RECT r = v->vr;
        if (!by_bar)
            items_rect(v, &r);
        x = x == v->ox ? x : imax((int)r.left, imin(x, r.right - w));
        y = y == v->oy ? y : imax((int)r.top, imin(y, r.bottom - h));
        if (x == v->ox && y == v->oy)
            return;
        v->ox = x;
        v->oy = y;
        if (by_bar) {
            set_bar(v, SB_HORZ, v->bar[SB_HORZ].cbSize != 0, r.right - r.left, w, x - r.left);
            set_bar(v, SB_VERT, v->bar[SB_VERT].cbSize != 0, r.bottom - r.top, h, y - r.top);
        } else {
            v->dirty = 1;
            settle(v);
        }
    } else if (v->type == LVS_LIST) {
        if (x == v->top)
            return;
        v->top = x;
    } else {
        if (x == v->hpos && y == v->top)
            return;
        v->top = y;
        v->hpos = x;
    }
    if (!icons(v)) {
        v->dirty = 1;
        settle(v);
    }
    header_scroll(v);
    if (icons(v))
        scrolled(v, ox - v->ox, oy - v->oy);
    else if (v->type == LVS_LIST)
        scrolled(v, (top - v->top) * v->colw, 0);
    else
        scrolled(v, hpos - v->hpos, (top - v->top) * v->rowh);
}

static void scroll_to(struct lv *v, int x, int y) { scroll_view(v, x, y, 0); }

/* LVM_SCROLL: by pixels, in whole rows and columns where there are. */
static int scroll_by(struct lv *v, int dx, int dy)
{
    if (v->style & LVS_NOSCROLL)
        return 0;
    settle(v);
    if (icons(v))
        scroll_to(v, v->ox + dx, v->oy + dy);
    else if (v->type == LVS_LIST) {
        if (dy)
            return 0;
        int cw = imax(v->colw, 1);
        scroll_to(v, v->top + (dx >= 0 ? (dx + cw - 1) / cw : -((cw - 1 - dx) / cw)), 0);
    } else
        scroll_to(v, v->hpos + dx, v->top + rnd(dy, v->rowh));
    return 1;
}

static int ensure_visible(struct lv *v, int i, int partial)
{
    if (i < 0 || i >= v->n || (v->style & LVS_NOSCROLL))
        return 0;
    settle(v);
    if (v->type == LVS_REPORT) {
        int rows = report_rows(v);
        if (i < v->top)
            scroll_to(v, v->hpos, i);
        else if (i >= v->top + imax(rows, 1) && !(partial && i == v->top + rows))
            scroll_to(v, v->hpos, i - imax(rows, 1) + 1);
        return 1;
    }
    RECT c;
    GetClientRect(v->h, &c);
    if (v->type == LVS_LIST) {
        int col = i / list_rows(v), page = imax(1, c.right / imax(v->colw, 1));
        if (col < v->top)
            scroll_to(v, col, 0);
        else if (col >= v->top + page)
            scroll_to(v, col - page + 1, 0);
        return 1;
    }
    struct parts p;
    item_parts(v, i, &p);
    int dx = 0, dy = 0;
    if (p.bounds.right > c.right)
        dx = p.bounds.right - c.right;
    if (p.bounds.left - dx < 0)
        dx = p.bounds.left;
    if (p.bounds.bottom > c.bottom)
        dy = p.bounds.bottom - c.bottom;
    if (p.bounds.top - dy < 0)
        dy = p.bounds.top;
    scroll_to(v, v->ox + dx, v->oy + dy);
    return 1;
}

static void on_scroll(struct lv *v, int bar, WPARAM wp)
{
    settle(v);
    RECT c;
    GetClientRect(v->h, &c);
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, 0, 0, 0, 0 };
    int list = v->type == LVS_LIST, report = v->type == LVS_REPORT, line = 1;
    /* both of the list view's messages move its one bar */
    if (!GetScrollInfo(v->h, list ? SB_HORZ : bar, &si) || !(GetWindowLongA(v->h, GWL_STYLE) & (list || bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL)))
        return;
    if (report && bar == SB_HORZ)
        line = 8;
    else if (icons(v))
        line = imax(1, (bar == SB_HORZ ? spacing_x(v) : spacing_y(v)) / 2);
    int p = si.nPos, page = imax((int)si.nPage, 1);
    switch (LOWORD(wp)) {
    case SB_LINEUP: p -= line; break;
    case SB_LINEDOWN: p += line; break;
    case SB_PAGEUP: p -= page; break;
    case SB_PAGEDOWN: p += page; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: p = si.nTrackPos; break;
    case SB_TOP: p = 0; break;
    case SB_BOTTOM: p = si.nMax; break;
    default: return;
    }
    p = imax(0, imin(p, si.nMax + 1 - page));
    if (list)
        scroll_to(v, p, 0);
    else if (report)
        scroll_to(v, bar == SB_HORZ ? p : v->hpos, bar == SB_HORZ ? v->top : p);
    else
        scroll_view(v, bar == SB_HORZ ? v->vr.left + p : v->ox, bar == SB_HORZ ? v->oy : v->vr.top + p, 1);
}

/* --------------------------------------------------------- hit tests */

/* The item at a point, what of it is there, and the column (-1: right
 * of all; 0 in the other views). With cells a point in a report's column
 * after the first is on its row, wherever the client area ends. */
static int hit(struct lv *v, int x, int y, UINT *flags, int *sub, int cells)
{
    RECT c;
    struct parts p;
    UINT out = 0;
    settle(v);
    GetClientRect(v->h, &c);
    out |= x < 0 ? LVHT_TOLEFT : x >= c.right ? LVHT_TORIGHT : 0;
    out |= y < 0 ? LVHT_ABOVE : y >= c.bottom ? LVHT_BELOW : 0;
    *flags = out ? out : LVHT_NOWHERE;
    *sub = 0;
    if (v->type == LVS_REPORT) {
        v->coldirty = 1;            /* a header told of an order says nothing */
        col_places(v);
        *sub = -1;
        for (int k = 0; k < v->ncol; k++)
            if (x + v->hpos >= v->col[k].x && x + v->hpos < v->col[k].x + v->col[k].w)
                *sub = k;
        /* truncating: a point just above the first row is on it, and
         * those further up have rows of their own, from -2 on */
        int i = (y - v->hdrh) / v->rowh;
        if (cells && *sub) {
            *flags = LVHT_NOWHERE;
            if (*sub < 0 || i == -1 || i + v->top >= v->n)
                return -1;
            int cx = x + v->hpos - v->col[*sub].x;
            *flags = cx < v->sx + 1 ? LVHT_ONITEMICON : LVHT_ONITEMLABEL;
            return i < 0 ? i : i + v->top;
        }
        if (out || i < 0 || i + v->top >= v->n)
            return -1;
        i += v->top;
        if (*sub > 0) {
            *flags = v->exs & LVS_EX_FULLROWSELECT ? LVHT_ONITEM : LVHT_NOWHERE;
            return v->exs & LVS_EX_FULLROWSELECT ? i : -1;
        }
        item_parts(v, i, &p);
        if (x >= p.icon.left - p.state + 1 && x < p.icon.left - 2)
            *flags = LVHT_ONITEMSTATEICON;
        else if (x >= p.icon.left && x < p.icon.right)
            *flags = LVHT_ONITEMICON;
        else if (x >= p.label.left && x < imin(p.label.right, p.label.left + label_width(v, i) + 8))
            *flags = LVHT_ONITEMLABEL;
        else if (*sub == 0 && (v->exs & LVS_EX_FULLROWSELECT))
            *flags = LVHT_ONITEM;
        else
            return -1;
        return i;
    }
    if (out)
        return -1;
    if (v->type == LVS_LIST) {
        int rows = list_rows(v), i = (v->top + x / imax(v->colw, 1)) * rows + y / v->rowh;
        if (y / v->rowh >= rows || i >= v->n)
            return -1;
        item_parts(v, i, &p);
        if (x < p.icon.left)
            *flags = LVHT_ONITEMSTATEICON;
        else if (x < p.icon.right)
            *flags = LVHT_ONITEMICON;
        else if (x < p.label.left + label_width(v, i) + 4)
            *flags = LVHT_ONITEMLABEL;
        return i;
    }
    int from = 0, to = v->n;
    if (v->od) {                    /* only the slot there, and the one before */
        struct grid g = grid(v);
        from = imax(0, slot_of(&g, x + v->ox, y + v->oy) - 1);
        to = imin(v->n, from + 3);
    }
    POINT pt = { x, y };
    for (int i = from; i < to; i++) {
        item_parts(v, i, &p);
        if (p.state) {
            int bottom = v->type == LVS_ICON ? p.icon.bottom - 2 : p.icon.bottom, right = p.icon.left + (v->type == LVS_ICON ? 8 : 0);
            RECT s = { right - v->stx, bottom - v->sty, right, bottom };
            if (PtInRect(&s, pt)) {
                *flags = LVHT_ONITEMSTATEICON;
                return i;
            }
        }
        if (PtInRect(&p.icon, pt) || PtInRect(&p.label, pt)) {
            *flags = PtInRect(&p.icon, pt) ? LVHT_ONITEMICON : LVHT_ONITEMLABEL;
            return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------ states */

static void deselect_all(struct lv *v, int except);
static int lv_change(struct lv *v, int i, UINT st, UINT mask);

static void put_state(struct lv *v, int i, UINT s)
{
    v->selcount += ((s & SEL) != 0) - ((raw_state(v, i) & SEL) != 0);
    if (v->od)
        v->od[i] = (unsigned char)(s & 15);
    else {
        if ((v->it[i].state ^ s) & LVIS_STATEIMAGEMASK)
            v->items_ok = 0;
        v->it[i].state = s;
    }
}

/* The state change of one item: LVN_ITEMCHANGING always, which may
 * refuse; the focus leaves its old item before this one has it;
 * LVN_ITEMCHANGED only of a change. bits is what else LVM_SETITEM sets:
 * then it finishes the job. */
static int may_change(struct lv *v, int i, UINT st, UINT mask, UINT bits)
{
    if ((v->style & LVS_SINGLESEL) && (st & mask & SEL))
        deselect_all(v, i);
    if (i >= v->n)
        return 0;
    if (!v->od && lvnotify(v, LVN_ITEMCHANGING, i, 0, st & mask, raw_state(v, i) & mask, bits, item_lp(v, i)))
        return 0;
    int had = v->focus >= 0;
    if ((st & mask & FOC) && had && v->focus != i)
        lv_change(v, v->focus, 0, FOC);
    v->hadfocus = had;
    return i < v->n;
}
static void now_changed(struct lv *v, int i, UINT st, UINT mask)
{
    put_state(v, i, (raw_state(v, i) & ~mask) | (st & mask));
    if (st & mask & FOC) {
        v->focus = i;
        if (v->mark < 0 && !v->hadfocus)
            v->mark = i;            /* only the first focus sets the mark */
    } else if ((mask & FOC) && v->focus == i)
        v->focus = -1;
}
static void lv_event(struct lv *v, DWORD event, int item)
{
    if (!v->dead)
        cc_event(event, v->h, item);
}
/* The WinEvents of an item's new state; a virtual list has none. */
static void state_events(struct lv *v, int i, UINT was)
{
    if (v->od || v->dead || i >= v->n)
        return;
    UINT now = v->it[i].state, diff = now ^ was;
    int alone = v->selcount == 1;
    if ((diff & FOC) && GetFocus() == v->h)
        lv_event(v, EVENT_OBJECT_FOCUS, now & FOC ? i + 1 : 0);
    if (diff & SEL)
        lv_event(v, !(now & SEL) ? EVENT_OBJECT_SELECTIONREMOVE : alone ? EVENT_OBJECT_SELECTION : EVENT_OBJECT_SELECTIONADD, i + 1);
    if (diff & LVIS_STATEIMAGEMASK)
        lv_event(v, EVENT_OBJECT_STATECHANGE, i + 1);
}
static int lv_change(struct lv *v, int i, UINT st, UINT mask)
{
    if (i < 0 || i >= v->n || !may_change(v, i, st, mask, LVIF_STATE))
        return 0;
    UINT was = raw_state(v, i);
    now_changed(v, i, st, mask);
    if (raw_state(v, i) != was) {
        lvnotify(v, LVN_ITEMCHANGED, i, 0, st & mask, was & mask, LVIF_STATE, item_lp(v, i));
        redraw_state(v, i);
        state_events(v, i, was);
    }
    return 1;
}

/* Tells the parent of a virtual list which items are asked for next. */
static void cache_hint(struct lv *v, int from, int to)
{
    NMLVCACHEHINT hint;
    memset(&hint, 0, sizeof hint);
    hint.iFrom = from;
    hint.iTo = to;
    cc_notify(v->h, LVN_ODCACHEHINT, &hint.hdr);
}

/* Changes a bit of all items, a virtual list's with one notification. */
static void od_all(struct lv *v, UINT st, UINT mask)
{
    if (!(st & mask) && (mask & SEL) && v->n)
        cache_hint(v, v->top, imin(v->n - 1, v->top + (v->type == LVS_REPORT ? report_rows(v) : v->n)));
    for (int i = 0; i < v->n; i++)
        put_state(v, i, (v->od[i] & ~mask) | (st & mask));
    change_all(v);
    lvnotify(v, LVN_ITEMCHANGED, -1, 0, st & mask, ~st & mask, LVIF_STATE, 0);
}

/* The focused item is asked in any case. */
static void deselect_all(struct lv *v, int except)
{
    if (v->od) {
        if (except >= 0 && v->selcount == 1 && except < v->n && (v->od[except] & SEL))
            return;
        if (v->selcount)
            od_all(v, 0, SEL);
        return;
    }
    if (v->focus >= 0 && v->focus != except)
        lv_change(v, v->focus, 0, SEL);
    for (int i = 0; i < v->n && v->selcount; i++)
        if (i != except && (v->it[i].state & SEL))
            lv_change(v, i, 0, SEL);
}

/* Items from the mark to one, all others not: by index, or in the icon
 * views those whose middle is in the rectangle around both. */
static void select_range(struct lv *v, int to)
{
    int from = v->mark >= 0 && v->mark < v->n ? v->mark : to, a = imin(from, to), b = imax(from, to);
    if (v->od) {
        deselect_all(v, -1);
        /* the icon views go a little past the end */
        b = imin(v->n - 1, b + (v->type == LVS_SMALLICON ? 2 : 0));
        if (a == b && !icons(v))
            lv_change(v, a, SEL, SEL);
        else {
            NMLVODSTATECHANGE o;
            memset(&o, 0, sizeof o);
            for (int i = a; i <= b; i++)
                put_state(v, i, v->od[i] | SEL);
            change_all(v);
            o.iFrom = a;
            o.iTo = b + icons(v);
            o.uNewState = SEL;
            cc_notify(v->h, LVN_ODSTATECHANGED, &o.hdr);
        }
        return;
    }
    if (!icons(v)) {
        for (int i = 0; i < v->n; i++)
            if ((i < a || i > b) && (v->it[i].state & SEL))
                lv_change(v, i, 0, SEL);
        for (int i = a; i <= b && i < v->n; i++)
            lv_change(v, i, SEL, SEL);
        return;
    }
    struct parts p, q;
    RECT all;
    item_parts(v, a, &p);
    item_parts(v, b, &q);
    UnionRect(&all, &p.bounds, &q.bounds);
    for (int i = 0; i < v->n; i++) {
        item_parts(v, i, &p);
        POINT m = { (p.bounds.left + p.bounds.right) / 2, (p.bounds.top + p.bounds.bottom) / 2 };
        lv_change(v, i, PtInRect(&all, m) ? SEL : 0, SEL);
    }
}

/* Focus to an item, alone or with the selection. */
static void move_focus(struct lv *v, int i, UINT with)
{
    if (v->focus >= 0 && v->focus != i)
        lv_change(v, v->focus, 0, FOC);
    lv_change(v, i, FOC | with, FOC | with);
}
static void select_only(struct lv *v, int i)
{
    if (!(v->style & LVS_SINGLESEL))
        deselect_all(v, -1);
    else if (!v->od && v->focus != i) {     /* the item is selected anew even if it is already */
        if (v->focus >= 0)
            lv_change(v, v->focus, 0, FOC);
        deselect_all(v, -1);
    }
    move_focus(v, i, SEL);
    if (i < v->n)
        v->mark = i;
}

/* LVM_SETITEMSTATE of all: selecting all in a single selection list, or
 * focusing all, is refused. */
static int change_every(struct lv *v, UINT st, UINT mask)
{
    if ((st & mask & FOC) || ((st & mask & SEL) && (v->style & LVS_SINGLESEL)))
        return 0;
    if (v->od) {
        if ((mask & FOC) && v->focus >= 0)
            lv_change(v, v->focus, 0, FOC);
        if ((st & mask & 15) || (mask & ~SEL & 15) || v->selcount)
            od_all(v, st, mask);
        return 1;
    }
    if (mask == SEL && !st && !v->selcount)
        return 1;
    for (int i = 0; i < v->n; i++)
        lv_change(v, i, st, mask);
    return 1;
}

static void toggle_check(struct lv *v, int i)
{
    if (i >= 0 && i < v->n && !v->od)
        lv_change(v, i, INDEXTOSTATEIMAGEMASK((v->it[i].state & LVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2) ? 1 : 2), LVIS_STATEIMAGEMASK);
}

/* ------------------------------------------------- inserting, setting */

static void free_item(struct lvitem *it)
{
    if (it->text && it->text != CB_TEXT)
        mem_free(it->text);
    for (int s = 0; s < it->nsub; s++)
        if (it->sub[s].text && it->sub[s].text != CB_TEXT)
            mem_free(it->sub[s].text);
    mem_free(it->sub);
}

static int grow(struct lv *v, int need)
{
    if (need <= v->cap)
        return 1;
    int nc = imax(v->cap, 16), size = ownerdata(v) ? 1 : sizeof *v->it;
    while (nc < need)
        nc = nc > 0x100000 ? need : nc * 2;
    void *was = ownerdata(v) ? (void *)v->od : (void *)v->it, *now = mem_alloc(nc * size);
    if (!now)
        return 0;
    if (was)
        memcpy(now, was, v->n * size);
    mem_free(was);
    if (ownerdata(v))
        v->od = now;
    else
        v->it = now;
    v->cap = nc;
    return 1;
}

static struct lvsub *need_sub(struct lvitem *it, int sub)
{
    if (sub > it->nsub) {
        struct lvsub *n = mem_alloc(sub * sizeof *n);
        if (!n)
            return NULL;
        if (it->sub)
            memcpy(n, it->sub, it->nsub * sizeof *n);
        for (int s = it->nsub; s < sub; s++)
            n[s].image = I_IMAGECALLBACK;
        mem_free(it->sub);
        it->sub = n;
        it->nsub = (short)sub;
    }
    return &it->sub[sub - 1];
}

static int set_item(struct lv *v, const LVITEMA *li)
{
    if (!li || !v->it || li->iItem < 0 || li->iItem >= v->n)
        return FALSE;
    int i = li->iItem;
    UINT m = li->mask;
    if (li->iSubItem) {
        /* a column's text, or its picture where it has one */
        if (li->iSubItem < 0 || li->iSubItem >= v->ncol || (m & ~(LVIF_TEXT | LVIF_STATE | (v->exs & LVS_EX_SUBITEMIMAGES ? LVIF_IMAGE : 0))))
            return FALSE;
        struct lvsub *s = need_sub(&v->it[i], li->iSubItem);
        if (!s)
            return FALSE;
        if (m & LVIF_TEXT)
            s->text = set_text(s->text, li->pszText);
        if (m & LVIF_IMAGE)
            s->image = li->iImage;
        if (m & LVIF_STATE)
            s->state = (s->state & ~li->stateMask) | (li->state & li->stateMask);
        redraw_item(v, i);
        return TRUE;
    }
    m &= LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM | LVIF_STATE | LVIF_INDENT;
    if (!m)
        return TRUE;
    UINT mask = m & LVIF_STATE ? li->stateMask : 0, st = li->state & mask;
    if (!may_change(v, i, st, mask, m))
        return FALSE;
    struct lvitem *it = &v->it[i];
    UINT was = it->state, changed = 0;
    redraw_item(v, i);
    if (m & LVIF_TEXT) {
        it->text = set_text(it->text, li->pszText);
        it->tw = it->ww = -1;
        v->items_ok = 0;
        changed |= LVIF_TEXT;
        if (v->type == LVS_LIST)
            v->widest = 1;
        if (v->type != LVS_REPORT)
            touch(v);
    }
    if ((m & LVIF_IMAGE) && it->image != li->iImage) {
        it->image = li->iImage;
        changed |= LVIF_IMAGE;
    }
    if ((m & LVIF_INDENT) && it->indent != li->iIndent) {
        it->indent = li->iIndent;
        changed |= LVIF_INDENT;
    }
    if ((m & LVIF_PARAM) && it->lp != li->lParam) {
        it->lp = li->lParam;
        changed |= LVIF_PARAM;
    }
    now_changed(v, i, st, mask);
    if (it->state != was)
        changed |= LVIF_STATE;
    if (changed) {
        redraw_item(v, i);
        lvnotify(v, LVN_ITEMCHANGED, i, 0, st, was & mask, changed, item_lp(v, i));
        if (changed & LVIF_TEXT)
            lv_event(v, EVENT_OBJECT_NAMECHANGE, i + 1);
        state_events(v, i, was);
    }
    return TRUE;
}

/* Rows from i on move: a report is drawn again from there. */
static void rows_moved(struct lv *v, int i)
{
    v->follow = 1;
    touch(v);
    if (v->noredraw)
        return;
    if (v->type == LVS_REPORT) {
        RECT c;
        GetClientRect(v->h, &c);
        c.top = v->hdrh + (imax(i, v->top) - v->top) * v->rowh;
        if (c.top < c.bottom)
            InvalidateRect(v->h, &c, TRUE);
    } else
        change_all(v);
}

static int insert_item(struct lv *v, const LVITEMA *li)
{
    DWORD way = v->style & (LVS_SORTASCENDING | LVS_SORTDESCENDING);
    if (!li || li->iSubItem || (li->iItem < 0 && !way))
        return -1;
    if (way && !v->od && (li->mask & LVIF_TEXT) && li->pszText == LPSTR_TEXTCALLBACKA)
        return -1;                  /* nothing to sort by */
    if (!grow(v, v->n + 1))
        return -1;
    way = li->iItem < 0 ? 0 : way;
    int i = imax(0, imin(li->iItem, v->n));
    if (v->od) {
        memmove(&v->od[i + 1], &v->od[i], v->n - i);
        v->od[i] = 0;
    } else {
        if (way && (li->mask & LVIF_TEXT) && li->pszText) {
            /* the list is in order already: look in the middle */
            int a = 0, b = v->n;
            char t[TEXT_MAX];
            while (a < b) {
                int m = (a + b) / 2, c = lstrcmpiA(li->pszText, item_text(v, m, 0, t));
                if (way & LVS_SORTDESCENDING ? c > 0 : c < 0)
                    b = m;
                else
                    a = m + 1;
            }
            i = imin(a, v->n);
        }
        struct lvitem *it = &v->it[i];
        memmove(it + 1, it, (v->n - i) * sizeof *it);
        memset(it, 0, sizeof *it);
        it->text = li->mask & LVIF_TEXT ? set_text(NULL, li->pszText) : NULL;
        it->image = li->mask & LVIF_IMAGE ? li->iImage : 0;
        it->indent = li->mask & LVIF_INDENT ? li->iIndent : 0;
        it->lp = li->mask & LVIF_PARAM ? li->lParam : 0;
        it->x = UNPLACED;
        it->tw = it->ww = -1;
    }
    v->n++;
    if (v->focus >= i)
        v->focus++;
    if (v->mark >= i)
        v->mark++;
    if (v->hot >= i)
        v->hot++;
    if (v->edit && v->edit_item >= i)
        v->edit_item++;
    v->unplaced = v->widest = 1;
    rows_moved(v, i);
    if (v->it) {
        /* the mask of the state does not matter here; the selection, the
         * focus and a check box are changes of the new item */
        UINT want = li->mask & LVIF_STATE ? li->state : 0;
        v->it[i].state = want & ~(FOC | SEL);
        if (want & (FOC | SEL))
            lv_change(v, i, want & (FOC | SEL), want & (FOC | SEL));
        if (v->exs & LVS_EX_CHECKBOXES)
            lv_change(v, i, INDEXTOSTATEIMAGEMASK(1), LVIS_STATEIMAGEMASK);
    }
    lvnotify(v, LVN_INSERTITEM, i, 0, 0, 0, 0, item_lp(v, i));
    lv_event(v, EVENT_OBJECT_CREATE, i + 1);
    return i;
}

static void end_edit(struct lv *v, int save);

static int delete_item(struct lv *v, int i)
{
    if (i < 0 || i >= v->n)
        return FALSE;
    end_edit(v, 0);
    lv_event(v, EVENT_OBJECT_DESTROY, i + 1);
    if (v->dead || i >= v->n)
        return FALSE;
    if (!v->od) {
        /* the selection goes, the focus moves on to a neighbour */
        lv_change(v, i, 0, SEL);
        if (v->focus == i && v->n > 1)
            lv_change(v, i + 1 < v->n ? i + 1 : i - 1, FOC, FOC);
    }
    lvnotify(v, LVN_DELETEITEM, i, 0, 0, 0, 0, item_lp(v, i));
    if (i >= v->n)
        return TRUE;
    put_state(v, i, 0);
    if (v->od)
        memmove(&v->od[i], &v->od[i + 1], v->n - i - 1);
    else {
        free_item(&v->it[i]);
        memmove(&v->it[i], &v->it[i + 1], (v->n - i - 1) * sizeof *v->it);
    }
    v->n--;
    if (v->focus == i)
        v->focus = -1;
    else if (v->focus > i)
        v->focus--;
    if (v->mark > i || v->mark >= v->n)
        v->mark--;
    if (v->hot == i)
        v->hot = -1;
    else if (v->hot > i)
        v->hot--;
    if (v->style & LVS_AUTOARRANGE)
        v->rearrange = 1;
    rows_moved(v, i);
    return TRUE;
}

/* LVN_DELETEALLITEMS, whose TRUE saves an LVN_DELETEITEM for each. */
static void delete_all(struct lv *v)
{
    end_edit(v, 0);
    int quiet = lvnotify(v, LVN_DELETEALLITEMS, -1, 0, 0, 0, 0, 0) != 0;
    v->focus = v->mark = v->hot = -1;
    v->selcount = 0;
    while (v->n) {
        int i = v->n - 1;
        if (!quiet)
            lvnotify(v, LVN_DELETEITEM, i, 0, 0, 0, 0, item_lp(v, i));
        if (i != v->n - 1)
            continue;               /* the parent deleted some, too */
        if (v->it)
            free_item(&v->it[i]);
        v->n = i;
    }
    v->top = v->ox = v->oy = 0;
    v->widest = 1;
    touch(v);
    change_all(v);
}
/* As on Windows 98 the items are said to be other ones, not each to go. */
static void all_gone(struct lv *v)
{
    lv_event(v, EVENT_OBJECT_REORDER, 0);
    lv_event(v, EVENT_OBJECT_DESTROY, 0);
    lv_event(v, EVENT_OBJECT_CREATE, 0);
}

static int get_item(struct lv *v, LVITEMA *li)
{
    if (!li || li->iItem < 0 || li->iItem >= v->n || li->iSubItem < 0)
        return FALSE;
    int i = li->iItem, sub = li->iSubItem;
    struct lvitem *it = v->it ? &v->it[i] : NULL;
    const char *t = stored_text(v, i, sub);
    UINT want = 0, cb = 0;
    LVITEMA a;
    char b[TEXT_MAX];
    a.pszText = b;
    if (li->mask & LVIF_PARAM)      /* the item's, for any column */
        li->lParam = item_lp(v, i);
    if (sub) {
        if (li->mask & LVIF_STATE) {
            li->state = it && sub <= it->nsub ? it->sub[sub - 1].state & li->stateMask : 0;
            cb = v->cbmask & li->stateMask;
            want |= cb ? LVIF_STATE : 0;
        }
        if ((li->mask & LVIF_IMAGE) && (v->exs & LVS_EX_SUBITEMIMAGES)) {
            li->iImage = it && sub <= it->nsub ? it->sub[sub - 1].image : I_IMAGECALLBACK;
            want |= li->iImage == I_IMAGECALLBACK ? LVIF_IMAGE : 0;
        }
    } else {
        if (li->mask & LVIF_IMAGE) {
            li->iImage = it ? it->image : I_IMAGECALLBACK;
            want |= li->iImage == I_IMAGECALLBACK ? LVIF_IMAGE : 0;
        }
        if (li->mask & LVIF_INDENT) {
            li->iIndent = it ? it->indent : I_INDENTCALLBACK;
            want |= li->iIndent == I_INDENTCALLBACK ? LVIF_INDENT : 0;
        }
        if (li->mask & LVIF_STATE) {
            li->state = raw_state(v, i) & li->stateMask;
            cb = v->cbmask & li->stateMask;
            want |= cb ? LVIF_STATE : 0;
        }
    }
    int text = (li->mask & LVIF_TEXT) && li->pszText && li->cchTextMax > 0;
    if (text && t == CB_TEXT)
        want |= LVIF_TEXT;
    if (li->mask & LVIF_NORECOMPUTE) {
        if (want & LVIF_TEXT)
            li->pszText = LPSTR_TEXTCALLBACKA;
        else if (text)
            strncpy_(li->pszText, t, (unsigned)li->cchTextMax);
        return TRUE;
    }
    if (want) {                     /* one question for all of it */
        ask(v, i, sub, want, cb, b, imin(li->cchTextMax, TEXT_MAX), &a);
        if (want & LVIF_IMAGE)
            li->iImage = a.iImage;
        if (want & LVIF_INDENT)
            li->iIndent = a.iIndent;
        if (want & LVIF_STATE)
            li->state = (li->state & ~cb) | (a.state & cb);
        t = want & LVIF_TEXT ? a.pszText : t;
    }
    if (text)
        strncpy_(li->pszText, t, (unsigned)li->cchTextMax);
    return TRUE;
}

/* ------------------------------------------------- sorting, finding */

struct by_program {
    struct lv *v;
    int by_index;                   /* LVM_SORTITEMSEX */
    PFNLVCOMPARE cmp;
    LPARAM data;
};
static int program_less(int a, int b, void *arg)
{
    struct by_program *p = arg;
    return p->cmp(p->by_index ? a : p->v->it[a].lp, p->by_index ? b : p->v->it[b].lp, p->data) < 0;
}
static int sort_items(struct lv *v, LPARAM data, PFNLVCOMPARE cmp, int by_index)
{
    if (!cmp || !v->it)
        return FALSE;
    if (!v->n)
        return TRUE;
    int n = v->n, *order = mem_alloc(2 * n * sizeof *order);
    struct lvitem *was = mem_alloc(n * sizeof *was);
    struct by_program by = { v, by_index, cmp, data };
    if (!order || !was) {
        mem_free(order);
        mem_free(was);
        return FALSE;
    }
    end_edit(v, 0);
    for (int i = 0; i < n; i++)
        order[i] = i;
    sort(order, order + n, n, program_less, &by);
    if (v->n == n) {
        memcpy(was, v->it, n * sizeof *was);
        for (int i = 0; i < n; i++) {
            v->it[i] = was[order[i]];
            if (icons(v)) {         /* the icons change places */
                v->it[i].x = was[i].x;
                v->it[i].y = was[i].y;
            }
            if (v->it[i].state & FOC)
                v->focus = i;
        }
        v->mark = v->focus;
    }
    mem_free(order);
    mem_free(was);
    change_all(v);
    return TRUE;
}

/* The nearest item to one side of a point in the icon views. */
static int nearest(struct lv *v, int x, int y, int skip, UINT dir)
{
    int best = -1;
    unsigned dist = 0xFFFFFFFF;
    for (int i = 0; i < v->n; i++) {
        int ix, iy;
        icon_pos(v, i, &ix, &iy);
        int dx = ix - x, dy = iy - y;
        if (i == skip || (dir == LVNI_ABOVE && dy >= 0) || (dir == LVNI_BELOW && dy <= 0) || (dir == LVNI_TOLEFT && dx >= 0) ||
            (dir == LVNI_TORIGHT && dx <= 0))
            continue;
        unsigned d = (unsigned)(dx * dx) + (unsigned)(dy * dy);
        if (d < dist) {
            dist = d;
            best = i;
        }
    }
    return best;
}

/* One step from an item: to the side, or in index order. */
static int step(struct lv *v, int i, UINT dir)
{
    if (!dir)
        return i + 1 < v->n ? i + 1 : -1;
    if (i < 0)
        return -1;
    dir = dir & LVNI_ABOVE ? LVNI_ABOVE : dir & LVNI_BELOW ? LVNI_BELOW : dir & LVNI_TOLEFT ? LVNI_TOLEFT : LVNI_TORIGHT;
    if (icons(v)) {
        int x, y;
        icon_pos(v, i, &x, &y);
        if (!v->od)
            return nearest(v, x, y, i, dir);
        struct grid g = grid(v);
        int across = dir == LVNI_TOLEFT || dir == LVNI_TORIGHT, d = across == !g.down ? 1 : g.n;
        if (across == !g.down && (dir == LVNI_TOLEFT || dir == LVNI_ABOVE ? i % g.n == 0 : i % g.n == g.n - 1))
            return -1;
        i += dir == LVNI_TOLEFT || dir == LVNI_ABOVE ? -d : d;
    } else if (dir == LVNI_ABOVE || dir == LVNI_BELOW)
        i += dir == LVNI_ABOVE ? -1 : 1;
    else if (v->type == LVS_LIST)   /* a report has nothing at its sides but itself */
        i += dir == LVNI_TOLEFT ? -list_rows(v) : list_rows(v);
    return i >= 0 && i < v->n ? i : -1;
}

static int next_item(struct lv *v, int start, UINT flags)
{
    static const struct { UINT ask, state; } st[] = { { LVNI_SELECTED, SEL }, { LVNI_FOCUSED, FOC }, { LVNI_CUT, LVIS_CUT }, { LVNI_DROPHILITED, LVIS_DROPHILITED } };
    UINT want = 0, dir = flags & (LVNI_ABOVE | LVNI_BELOW | LVNI_TOLEFT | LVNI_TORIGHT);
    if (start < -1 || start >= v->n)
        return -1;
    for (int k = 0; k < 4; k++)
        want |= flags & st[k].ask ? st[k].state : 0;
    if (!dir && want == FOC)
        return v->focus > start ? v->focus : -1;
    if (dir)
        settle(v);
    int i = start, left = v->n;
    while ((i = step(v, i, dir)) >= 0 && left-- > 0) {
        if (!want || item_state(v, i, want) == want)
            return i;
        if (i == start)
            break;
    }
    return -1;
}

static int find_item(struct lv *v, int start, const LVFINDINFOA *f)
{
    if (!f || start < -1)
        return -1;
    if (v->od) {
        NMLVFINDITEMA n;
        WCHAR w[TEXT_MAX];
        memset(&n, 0, sizeof n);
        n.iStart = start + 1;       /* where to start, not what to skip */
        n.lvfi = *f;
        if (n.lvfi.flags & LVFI_SUBSTRING && !(n.lvfi.flags & LVFI_PARTIAL))
            n.lvfi.flags |= LVFI_PARTIAL;
        if (v->unicode && (f->flags & (LVFI_STRING | LVFI_PARTIAL | LVFI_SUBSTRING)) && f->psz) {
            MultiByteToWideChar(CP_ACP, 0, f->psz, -1, w, TEXT_MAX);
            n.lvfi.psz = (char *)w;
        }
        return (int)cc_notify(v->h, v->unicode ? LVN_ODFINDITEMW : LVN_ODFINDITEMA, &n.hdr);
    }
    if (start >= v->n)
        return -1;
    if (f->flags & LVFI_NEARESTXY) {
        settle(v);
        return icons(v) ? nearest(v, f->pt.x + v->ox, f->pt.y + v->oy, -1, f->vkDirection == VK_UP ? LVNI_ABOVE : f->vkDirection == VK_DOWN ? LVNI_BELOW :
                                  f->vkDirection == VK_LEFT ? LVNI_TOLEFT : LVNI_TORIGHT) : -1;
    }
    unsigned len = f->psz && !(f->flags & LVFI_PARAM) ? strlen(f->psz) : 0;
    if (!(f->flags & LVFI_PARAM) && !f->psz)
        return -1;
    for (int k = 1; k <= v->n; k++) {
        int i = start + k;
        if (i >= v->n) {
            if (!(f->flags & LVFI_WRAP))
                return -1;
            i -= v->n;
        }
        if (f->flags & LVFI_PARAM) {
            if (v->it[i].lp == f->lParam)
                return i;
            continue;
        }
        char b[TEXT_MAX], head[TEXT_MAX];
        const char *t = item_text(v, i, 0, b);
        if (f->flags & (LVFI_PARTIAL | LVFI_SUBSTRING) && len < sizeof head) {
            strncpy_(head, t, len + 1);
            t = head;
        }
        if (!lstrcmpiA(t, f->psz))
            return i;
    }
    return -1;
}

/* ---------------------------------------------------------- painting */

/* How an item shows: like the selection, like the selection of a list
 * without the focus (LVS_SHOWSELALWAYS), or plain. */
enum { PLAIN, HIGH, FADED };

static void fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

static void draw_image(struct il_hold *from, HIMAGELIST l, int i, HDC dc, int x, int y, UINT state, int high, COLORREF bk)
{
    UINT st = ILD_TRANSPARENT | (state & LVIS_OVERLAYMASK);
    if (!l || i < 0)
        return;
    if (state & LVIS_CUT)           /* half gone */
        il_draw(from, l, i, dc, x, y, 0, 0, CLR_NONE, bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : bk, st | ILD_BLEND50);
    else
        il_draw(from, l, i, dc, x, y, 0, 0, CLR_NONE, CLR_DEFAULT, st | (high ? ILD_BLEND50 : 0));
}

/* What drawing an item needs, asked for at once. */
struct look {
    UINT state;
    int image, how, focus;
    COLORREF fg, bk;                /* of its text, when plain */
    const char *text;
    int width;                      /* of the text in the list's font */
    struct il_hold *from;           /* [3]: for the image lists */
};
/* The width of an item's text t, which is measured once if it is kept here. */
static int shown_width(struct lv *v, int i, const char *t)
{
    return v->it && i < v->n && t == v->it[i].text ? label_width(v, i) : text_width(v, t);
}
static void release(struct il_hold *from)
{
    for (int k = 0; k < 3; k++)
        il_release(&from[k]);
}

/* The first column, or all of an item in the other views. */
static void draw_label(struct lv *v, HDC dc, const struct parts *p, struct look *k)
{
    RECT r = p->label, t;
    int icon = v->type == LVS_ICON, x = p->icon.left + (icon ? 8 : 0), y = p->icon.top + (icon ? 2 : 0);
    if (p->state) {     /* ends where the picture does; in a report it is cut there */
        int pic = icon ? v->ly : v->sy, report = v->type == LVS_REPORT;
        il_draw(&k->from[LVSIL_STATE], v->il[LVSIL_STATE], (int)((k->state & LVIS_STATEIMAGEMASK) >> 12) - 1, dc, x - v->stx, report || !pic ? y : y + pic - v->sty,
                         v->stx, report && pic ? imin(pic, v->sty) : v->sty, CLR_NONE, CLR_DEFAULT, ILD_TRANSPARENT);
    }
    int pics = icon ? LVSIL_NORMAL : LVSIL_SMALL;
    draw_image(&k->from[pics], v->il[pics], k->image, dc, x, y, k->state, k->how == HIGH, v->bk);
    if (v->type == LVS_REPORT)
        r.right = v->exs & LVS_EX_FULLROWSELECT ? p->bounds.right : imin(r.right, r.left + k->width + 8);
    else if (v->type == LVS_LIST)
        r.right = imin(r.right, r.left + k->width + 4);
    if (k->how != PLAIN)
        fill(dc, &r, GetSysColor(k->how == HIGH ? COLOR_HIGHLIGHT : COLOR_3DFACE));
    else if (k->bk != CLR_NONE && (k->bk != CLR_DEFAULT || (icon && v->bk != CLR_NONE)))    /* labels may lie over others */
        fill(dc, &r, k->bk == CLR_DEFAULT ? v->bk : k->bk);
    SetTextColor(dc, k->how == HIGH ? GetSysColor(COLOR_HIGHLIGHTTEXT) : k->how == FADED ? GetSysColor(COLOR_BTNTEXT) : k->fg);
    t = r;
    t.left += 2;
    t.right = v->type == LVS_REPORT ? p->label.right - 2 : r.right;
    if (icon && !(v->style & LVS_NOLABELWRAP)) {
        t.right -= 2;
        if (p->hidden)          /* the second line ends in "..." */
            t.bottom = t.top + 2 * v->texth - 1;
        DrawTextA(dc, k->text, -1, &t, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
    } else
        DrawTextA(dc, k->text, -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | (v->type == LVS_REPORT ? DT_END_ELLIPSIS | DT_VCENTER : v->type == LVS_LIST || !icon ? DT_VCENTER : 0));
    if (k->focus && k->how != FADED) {
        SetTextColor(dc, 0);
        DrawFocusRect(dc, &r);
    }
}

/* Column c of a report row, but the first. */
static void draw_sub(struct lv *v, HDC dc, int i, int c, const struct parts *p, struct look *k)
{
    char b[TEXT_MAX];
    int x = v->col[c].x - v->hpos, w = v->col[c].w, full = v->exs & LVS_EX_FULLROWSELECT;
    RECT r = { x, p->bounds.top, x + w, p->bounds.bottom };
    if (!RectVisible(dc, &r) || w <= 0)
        return;
    const char *t = item_text(v, i, c, b);
    if (!(full && k->how != PLAIN) && k->bk != CLR_NONE && k->bk != CLR_DEFAULT)
        fill(dc, &r, k->bk);
    if (v->exs & LVS_EX_SUBITEMIMAGES) {
        int im = v->it && i < v->n && c <= v->it[i].nsub ? v->it[i].sub[c - 1].image : I_IMAGECALLBACK;
        if (im == I_IMAGECALLBACK) {
            LVITEMA a;
            ask(v, i, c, LVIF_IMAGE, 0, NULL, 0, &a);
            im = a.iImage;
        }
        if (im >= 0 && v->sx) {
            draw_image(&k->from[LVSIL_SMALL], v->il[LVSIL_SMALL], im, dc, x + 2, r.top, 0, full && k->how == HIGH, v->bk);
            r.left += v->sx;
        }
    }
    UINT just = v->col[c].fmt & LVCFMT_JUSTIFYMASK;
    r.left += 6;
    r.right -= 6;
    SetTextColor(dc, full && k->how == HIGH ? GetSysColor(COLOR_HIGHLIGHTTEXT) : full && k->how == FADED ? GetSysColor(COLOR_BTNTEXT) : k->fg);
    DrawTextA(dc, t, -1, &r, (just == LVCFMT_RIGHT ? DT_RIGHT : just == LVCFMT_CENTER ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void draw_grid(struct lv *v, HDC dc, const RECT *c)
{
    HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DFACE));
    HGDIOBJ o = SelectObject(dc, pen);
    for (int k = 0; k < v->ncol; k++) {
        int x = v->col[k].x + v->col[k].w - v->hpos;
        MoveToEx(dc, x, v->hdrh - v->gap, NULL);
        LineTo(dc, x, c->bottom);
    }
    for (int y = v->hdrh - 1; y < c->bottom; y += v->rowh) {
        MoveToEx(dc, 0, y, NULL);
        LineTo(dc, c->right, y);
    }
    SelectObject(dc, o);
    DeleteObject(pen);
}

static LRESULT cd_send(struct lv *v, NMLVCUSTOMDRAW *cd, DWORD stage)
{
    cd->nmcd.dwDrawStage = stage;
    return cc_notify(v->h, NM_CUSTOMDRAW, &cd->nmcd.hdr);
}

static void draw_item(struct lv *v, HDC dc, struct il_hold *from, const RECT *clip, int i, int hasfocus, LRESULT told)
{
    struct parts p;
    struct look k;
    char buf[TEXT_MAX];
    item_parts(v, i, &p);
    RECT seen;
    if (i >= v->n || !(v->type == LVS_REPORT || (IntersectRect(&seen, clip, &p.bounds) && RectVisible(dc, &p.bounds))))
        return;
    k.state = item_state(v, i, 0xFFFF);
    k.how = k.state & LVIS_DROPHILITED ? HIGH : !(k.state & SEL) ? PLAIN : hasfocus ? HIGH : v->style & LVS_SHOWSELALWAYS ? FADED : PLAIN;
    k.focus = (k.state & FOC) && hasfocus;
    NMLVCUSTOMDRAW cd;
    LRESULT ans = CDRF_DODEFAULT;
    k.fg = v->fg == CLR_DEFAULT ? GetSysColor(COLOR_WINDOWTEXT) : v->fg;
    k.bk = v->textbk;
    if (told & CDRF_NOTIFYITEMDRAW) {
        memset(&cd, 0, sizeof cd);
        cd.nmcd.hdc = dc;
        cd.nmcd.rc = p.bounds;
        cd.nmcd.dwItemSpec = (DWORD_PTR)i;
        cd.nmcd.uItemState = CDIS_SHOWKEYBOARDCUES | (k.state & SEL ? CDIS_SELECTED : 0) | (k.focus ? CDIS_FOCUS : 0);
        cd.nmcd.lItemlParam = item_lp(v, i);
        cd.clrText = v->fg;
        cd.clrTextBk = v->textbk;
        ans = cd_send(v, &cd, CDDS_ITEMPREPAINT);
        if ((ans & CDRF_SKIPDEFAULT) || i >= v->n)
            return;
        k.fg = cd.clrText == CLR_DEFAULT ? k.fg : cd.clrText;
        k.bk = cd.clrTextBk;
    }
    if ((v->style & LVS_OWNERDRAWFIXED) && v->type == LVS_REPORT) {
        DRAWITEMSTRUCT di;
        memset(&di, 0, sizeof di);
        di.CtlType = ODT_LISTVIEW;
        di.CtlID = GetDlgCtrlID(v->h);
        di.itemID = i;
        di.itemAction = ODA_DRAWENTIRE;
        di.itemState = (k.state & SEL ? ODS_SELECTED : 0) | (k.focus ? ODS_FOCUS : 0);
        di.hwndItem = v->h;
        di.hDC = dc;
        di.rcItem = p.bounds;
        di.itemData = item_lp(v, i);
        SendMessageA(GetParent(v->h), WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        if (ans & CDRF_NOTIFYPOSTPAINT)
            cd_send(v, &cd, CDDS_ITEMPOSTPAINT);
        return;
    }
    /* what the item is like, in one question when the parent has it */
    LVITEMA a;
    const char *t = stored_text(v, i, 0);
    UINT want = t == CB_TEXT ? LVIF_TEXT : 0;
    k.image = v->it ? v->it[i].image : I_IMAGECALLBACK;
    if (k.image == I_IMAGECALLBACK && v->il[v->type == LVS_ICON ? LVSIL_NORMAL : LVSIL_SMALL])
        want |= LVIF_IMAGE;
    if (want) {
        ask(v, i, 0, want, 0, buf, TEXT_MAX, &a);
        t = want & LVIF_TEXT ? a.pszText : t;
        k.image = want & LVIF_IMAGE ? a.iImage : k.image;
        if (i >= v->n)
            return;
    }
    k.text = t;
    k.width = v->type == LVS_LIST || (v->type == LVS_REPORT && !(v->exs & LVS_EX_FULLROWSELECT)) ? shown_width(v, i, t) : 0;
    k.from = from;
    int cols = v->type == LVS_REPORT ? v->ncol : 0;
    for (int c = 0; c < imax(cols, 1); c++) {
        LRESULT sub = CDRF_DODEFAULT;
        struct look one = k;
        if (cols && (told & CDRF_NOTIFYITEMDRAW) && (ans & CDRF_NOTIFYSUBITEMDRAW)) {
            cd.iSubItem = c;
            SetRect(&cd.nmcd.rc, v->col[c].x - v->hpos, p.bounds.top, v->col[c].x + v->col[c].w - v->hpos, p.bounds.bottom);
            sub = cd_send(v, &cd, CDDS_ITEMPREPAINT | CDDS_SUBITEM);
            if (i >= v->n || c >= v->ncol)
                return;
            one.fg = cd.clrText == CLR_DEFAULT ? k.fg : cd.clrText;
            one.bk = cd.clrTextBk;
        }
        if (!(sub & CDRF_SKIPDEFAULT)) {
            if (c == 0)
                draw_label(v, dc, &p, &one);
            else
                draw_sub(v, dc, i, c, &p, &one);
        }
        if (sub & CDRF_NOTIFYPOSTPAINT)
            cd_send(v, &cd, CDDS_ITEMPOSTPAINT | CDDS_SUBITEM);
        if (i >= v->n || (cols && c >= v->ncol))
            return;
    }
    if (ans & CDRF_NOTIFYPOSTPAINT) {
        cd.iSubItem = 0;
        cd.nmcd.rc = p.bounds;
        cd_send(v, &cd, CDDS_ITEMPOSTPAINT);
    }
}

static void paint(struct lv *v, HDC given)
{
    PAINTSTRUCT ps;
    if (v->noredraw) {              /* WM_SETREDRAW FALSE: validate only */
        if (!given) {
            BeginPaint(v->h, &ps);
            EndPaint(v->h, &ps);
        }
        return;
    }
    settle(v);                      /* before BeginPaint: scroll bars may come */
    if (!given && v->hdrh) {        /* the header first, then without its place */
        RECT r;
        GetClientRect(v->h, &r);
        r.bottom = v->hdrh - v->gap;
        UpdateWindow(v->hdr);
        ValidateRect(v->h, &r);
    }
    HDC dc = given ? given : BeginPaint(v->h, &ps);
    RECT c, clip;
    GetClientRect(v->h, &c);
    c.top = v->type == LVS_REPORT ? v->hdrh - v->gap : 0;
    HGDIOBJ of = SelectObject(dc, list_font(v));
    int save = SaveDC(dc), hasfocus = GetFocus() == v->h;
    SetBkMode(dc, TRANSPARENT);
    IntersectClipRect(dc, 0, c.top, c.right, c.bottom);
    NMLVCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = c;
    cd.clrText = v->fg;
    cd.clrTextBk = v->textbk;
    LRESULT told = cd_send(v, &cd, CDDS_PREPAINT);
    if (!(told & CDRF_SKIPDEFAULT) && v->n) {
        struct il_hold pics[3];
        memset(pics, 0, sizeof pics);
        int from = 0, to = v->n - 1;
        if (GetClipBox(dc, &clip) == NULLREGION)
            SetRect(&clip, 0, 0, 0, 0);
        v->coldirty = 1;
        if (v->type == LVS_REPORT) {
            col_places(v);
            from = v->top + imax(0, (clip.top - v->hdrh) / v->rowh);
            to = imin(to, v->top + (clip.bottom - 1 - v->hdrh) / v->rowh);
        } else if (v->type == LVS_LIST) {
            int rows = list_rows(v);
            from = v->top * rows;
            to = imin(to, (v->top + (clip.right - 1) / imax(v->colw, 1) + 1) * rows - 1);
        } else if (v->od) {
            struct grid g = grid(v);
            int a = slot_of(&g, clip.left + v->ox, clip.top + v->oy), b = slot_of(&g, clip.right + v->ox, clip.bottom + v->oy);
            from = imax(0, a - a % g.n - g.n);
            to = imin(to, b - b % g.n + 2 * g.n - 1);
        }
        if (v->od && from <= to && !IsRectEmpty(&clip))
            cache_hint(v, from, to);
        /* icons from the last, so that the first is on top */
        if (!IsRectEmpty(&clip)) {
            if (icons(v)) {
                /* most are out of sight: the rows where one may be seen */
                int high = v->type == LVS_ICON ? v->ly + 6 + 2 * v->texth : v->rowh, y0 = clip.top + v->oy - high, y1 = clip.bottom + v->oy + 2;
                for (int i = imin(to, v->n - 1); i >= from; i--)
                    if (!v->it || i >= v->n || (v->it[i].y > y0 && v->it[i].y < y1))
                        draw_item(v, dc, pics, &clip, i, hasfocus, told);
            } else
                for (int i = from; i <= to && i < v->n; i++)
                    draw_item(v, dc, pics, &clip, i, hasfocus, told);
        }
        release(pics);
    }
    if (!(told & CDRF_SKIPDEFAULT)) {
        if (v->type == LVS_REPORT && (v->exs & LVS_EX_GRIDLINES))
            draw_grid(v, dc, &c);
        if (told & CDRF_NOTIFYPOSTPAINT)
            cd_send(v, &cd, CDDS_POSTPAINT);
    }
    RestoreDC(dc, save);
    SelectObject(dc, of);
    if (!given)
        EndPaint(v->h, &ps);
}

/* LVM_CREATEDRAGIMAGE: the icon and the label as one picture. */
static HIMAGELIST drag_image(struct lv *v, int i, POINT *at)
{
    struct parts p;
    if (i < 0 || i >= v->n || !at)
        return NULL;
    settle(v);
    item_parts(v, i, &p);
    if (v->type == LVS_REPORT || v->type == LVS_LIST)
        p.bounds.right = imin(p.bounds.right, p.label.left + label_width(v, i) + 4);
    p.bounds.left = p.icon.left;
    int w = p.bounds.right - p.bounds.left, h = p.bounds.bottom - p.bounds.top;
    HDC wd = GetDC(v->h), dc = CreateCompatibleDC(wd);
    HBITMAP b = CreateCompatibleBitmap(wd, imax(w, 1), imax(h, 1));
    HIMAGELIST l = ImageList_Create(imax(w, 1), imax(h, 1), ILC_COLOR24 | ILC_MASK, 1, 1);
    if (dc && b && l) {
        HGDIOBJ ob = SelectObject(dc, b), of = SelectObject(dc, list_font(v));
        RECT all = { 0, 0, w, h };
        COLORREF bk = GetSysColor(COLOR_WINDOW);
        fill(dc, &all, bk);
        SetBkMode(dc, TRANSPARENT);
        SetViewportOrgEx(dc, -p.bounds.left, -p.bounds.top, NULL);
        /* as it is, without the selection */
        UINT was = raw_state(v, i);
        struct look k;
        struct il_hold pics[3];
        char buf[TEXT_MAX];
        LVITEMA a;
        memset(pics, 0, sizeof pics);
        k.state = was & LVIS_OVERLAYMASK;
        k.how = PLAIN;
        k.focus = 0;
        k.fg = v->fg == CLR_DEFAULT ? GetSysColor(COLOR_WINDOWTEXT) : v->fg;
        k.bk = CLR_NONE;
        ask(v, i, 0, LVIF_IMAGE, 0, NULL, 0, &a);
        k.image = v->it && v->it[i].image != I_IMAGECALLBACK ? v->it[i].image : a.iImage;
        k.text = item_text(v, i, 0, buf);
        k.width = shown_width(v, i, k.text);
        k.from = pics;
        p.state = 0;
        draw_label(v, dc, &p, &k);
        release(pics);
        SelectObject(dc, of);
        SelectObject(dc, ob);
        ImageList_AddMasked(l, b, bk);
    }
    at->x = p.bounds.left;
    at->y = p.bounds.top;
    DeleteDC(dc);
    DeleteObject(b);
    ReleaseDC(v->h, wd);
    return l;
}

/* The pictures of LVS_EX_CHECKBOXES. */
static HIMAGELIST check_images(struct lv *v)
{
    HIMAGELIST l = ImageList_Create(16, 16, ILC_COLOR24 | ILC_MASK, 2, 1);
    HDC wd = GetDC(v->h), dc = CreateCompatibleDC(wd);
    COLORREF none = RGB(255, 0, 255);
    for (int k = 0; k < 2; k++) {
        HBITMAP b = CreateCompatibleBitmap(wd, 16, 16);
        HGDIOBJ o = SelectObject(dc, b);
        RECT r = { 0, 0, 16, 16 }, box = { 2, 2, 15, 15 };
        fill(dc, &r, none);
        fill(dc, &box, GetSysColor(COLOR_WINDOW));
        FrameRect(dc, &box, GetSysColorBrush(COLOR_GRAYTEXT));
        for (int i = 0; k && i < 7; i++) {      /* the tick: seven strokes, three high */
            RECT t = { 5 + i, i < 2 ? 7 + i : 11 - i, 6 + i, i < 2 ? 10 + i : 14 - i };
            fill(dc, &t, GetSysColor(COLOR_WINDOWTEXT));
        }
        SelectObject(dc, o);
        ImageList_AddMasked(l, b, none);
        DeleteObject(b);
    }
    DeleteDC(dc);
    ReleaseDC(v->h, wd);
    return l;
}

/* ----------------------------------------------------------- columns */

/* Column i comes (by 1) or goes (by -1): the items' texts go with it. */
static void shift_subs(struct lv *v, int i, int by)
{
    for (int k = 0; v->it && k < v->n; k++) {
        struct lvitem *it = &v->it[k];
        if (i < 1 || i > it->nsub)
            continue;
        if (by > 0) {
            if (!need_sub(it, it->nsub + 1))
                continue;
            memmove(&it->sub[i], &it->sub[i - 1], (it->nsub - i) * sizeof *it->sub);
        } else {
            set_text(it->sub[i - 1].text, LPSTR_TEXTCALLBACKA);
            memmove(&it->sub[i - 1], &it->sub[i], (it->nsub - i) * sizeof *it->sub);
        }
        struct lvsub *s = &it->sub[by > 0 ? i - 1 : it->nsub - 1];
        s->text = NULL;
        s->image = I_IMAGECALLBACK;
        if (by < 0)
            it->nsub--;
    }
}

static void cols_changed(struct lv *v)
{
    v->coldirty = 1;
    touch(v);
    if (v->type == LVS_REPORT)
        change_all(v);
}

/* The parts of a column the header keeps. */
static UINT to_header(const LVCOLUMNA *lc, int i, HDITEMA *hi)
{
    memset(hi, 0, sizeof *hi);
    if (lc->mask & LVCF_FMT) {      /* the first column is always left aligned */
        hi->mask |= HDI_FORMAT;
        hi->fmt = HDF_STRING | (lc->fmt & ~(i ? 0 : LVCFMT_JUSTIFYMASK));
    }
    if (lc->mask & LVCF_WIDTH) {
        hi->mask |= HDI_WIDTH;
        hi->cxy = imax(lc->cx, 0);
    }
    if (lc->mask & LVCF_TEXT) {
        hi->mask |= HDI_TEXT;
        hi->pszText = lc->pszText;
    }
    if (lc->mask & LVCF_IMAGE) {
        hi->mask |= HDI_IMAGE;
        hi->iImage = lc->iImage;
    }
    if (lc->mask & LVCF_ORDER) {
        hi->mask |= HDI_ORDER;
        hi->iOrder = lc->iOrder;
    }
    return hi->mask;
}

static int insert_col(struct lv *v, int i, const LVCOLUMNA *lc)
{
    if (!lc || i < 0 || !need_header(v))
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
    i = imin(i, v->ncol);
    HDITEMA hi;
    to_header(lc, i, &hi);
    hi.mask |= HDI_FORMAT | HDI_WIDTH;
    if (!(lc->mask & LVCF_FMT))
        hi.fmt = HDF_STRING;
    if (!(lc->mask & LVCF_WIDTH))
        hi.cxy = 10;
    if (SendMessageA(v->hdr, HDM_INSERTITEMA, i, (LPARAM)&hi) < 0 || v->dead)
        return -1;
    memmove(&v->col[i + 1], &v->col[i], (v->ncol - i) * sizeof *v->col);
    v->col[i].fmt = hi.fmt;
    v->col[i].sub = lc->mask & LVCF_SUBITEM ? lc->iSubItem : i;
    v->ncol++;
    shift_subs(v, i, 1);
    cols_changed(v);
    return i;
}

static int set_col(struct lv *v, int i, const LVCOLUMNA *lc)
{
    HDITEMA hi;
    if (!lc || i < 0 || i >= v->ncol)
        return FALSE;
    if (to_header(lc, i, &hi)) {
        if (hi.mask & HDI_FORMAT)
            v->col[i].fmt = hi.fmt;
        if (!SendMessageA(v->hdr, HDM_SETITEMA, i, (LPARAM)&hi) || i >= v->ncol)
            return FALSE;
    }
    if (lc->mask & LVCF_SUBITEM)
        v->col[i].sub = lc->iSubItem;
    cols_changed(v);
    return TRUE;
}

static int get_col(struct lv *v, int i, LVCOLUMNA *lc)
{
    if (!lc || i < 0 || i >= v->ncol)
        return FALSE;
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    hi.mask = HDI_WIDTH | HDI_FORMAT | HDI_ORDER | HDI_IMAGE | (lc->mask & LVCF_TEXT ? HDI_TEXT : 0);
    hi.pszText = lc->pszText;
    hi.cchTextMax = lc->cchTextMax;
    SendMessageA(v->hdr, HDM_GETITEMA, i, (LPARAM)&hi);
    if (lc->mask & LVCF_FMT)
        lc->fmt = v->col[i].fmt;
    if (lc->mask & LVCF_WIDTH)
        lc->cx = hi.cxy;
    if (lc->mask & LVCF_SUBITEM)
        lc->iSubItem = v->col[i].sub;
    if (lc->mask & LVCF_ORDER)
        lc->iOrder = hi.iOrder;
    if (lc->mask & LVCF_IMAGE)
        lc->iImage = hi.iImage < 0 ? 0 : hi.iImage;
    return TRUE;
}

static int delete_col(struct lv *v, int i)
{
    if (i < 0 || i >= v->ncol || !SendMessageA(v->hdr, HDM_DELETEITEM, i, 0) || i >= v->ncol)
        return FALSE;
    memmove(&v->col[i], &v->col[i + 1], (v->ncol - i - 1) * sizeof *v->col);
    v->ncol--;
    shift_subs(v, i, -1);
    cols_changed(v);
    return TRUE;
}

/* A width in pixels, or for a negative one what fits the texts, with
 * LVSCW_AUTOSIZE_USEHEADER the header's, too. */
static void rescale(struct lv *v, const struct grid *from, int fromdx);
static int set_col_width(struct lv *v, int i, int cx)
{
    if (v->type == LVS_LIST) {
        if (i)
            return FALSE;
        v->colset = cx > 0;
        v->widest = cx <= 0;
        if (cx > 0)
            v->colw = cx;
        touch(v);
        change_all(v);
        return TRUE;
    }
    if (icons(v)) {                 /* taken, though the answer is no */
        if (cx > 0) {
            settle(v);
            struct grid was = grid(v);
            v->colw = cx;
            rescale(v, &was, icon_dx(v));
            touch(v);
            change_all(v);
        }
        return FALSE;
    }
    if (i < 0 || i >= v->ncol)
        return FALSE;
    if (cx < 0) {
        char b[TEXT_MAX];
        int w = 0, from = v->od ? v->top : 0, to = v->od ? imin(v->n, v->top + report_rows(v) + 1) : v->n;
        for (int k = from; k < to && k < v->n; k++)
            w = imax(w, i ? text_width(v, item_text(v, k, i, b)) : label_width(v, k) + (v->it ? v->it[k].indent * v->sx : 0));
        w += i ? 12 : 8 + v->sx + v->stx;
        if (cx == LVSCW_AUTOSIZE_USEHEADER) {
            HDITEMA hi;
            hi.mask = HDI_TEXT;
            hi.pszText = b;
            hi.cchTextMax = sizeof b;
            b[0] = 0;
            SendMessageA(v->hdr, HDM_GETITEMA, i, (LPARAM)&hi);
            w = imax(w, text_width(v, b) + 12);
        }
        cx = w;
    }
    LVCOLUMNA lc;
    lc.mask = LVCF_WIDTH;
    lc.cx = cx;
    return set_col(v, i, &lc);
}

/* LVM_APPROXIMATEVIEWRECT: the size for n items. */
static LRESULT approximate(struct lv *v, int n, LPARAM size)
{
    int w = (short)LOWORD(size), h = (short)HIWORD(size), cw, rh;
    RECT c;
    GetClientRect(v->h, &c);
    if (n == -1)
        n = v->n;
    if (w == -1)
        w = c.right;
    if (h == -1)
        h = c.bottom;
    if (v->type == LVS_REPORT) {
        col_places(v);
        return MAKELONG(v->totw, v->hdrh + (n + 1) * v->rowh);
    }
    widest(v);
    cw = imax(1, v->type == LVS_ICON ? spacing_x(v) : v->colw);
    rh = imax(1, v->type == LVS_ICON ? spacing_y(v) : v->rowh);
    if (v->type == LVS_LIST) {
        int rows = imax(1, imin(h / rh, n));
        return MAKELONG(2 + (n + rows - 1) / rows * cw, 2 + rows * rh);
    }
    int cols = imax(1, imin(w / cw, n));
    return MAKELONG(2 + cols * cw, 2 + (n + cols - 1) / cols * rh);
}

/* ------------------------------------------------------- label edit */

/* The box around the text as it is now: under a large icon as wide as
 * its longest line and centred, else from the label's left. */
static void fit_edit(struct lv *v)
{
    char b[TEXT_MAX];
    struct parts p;
    RECT c;
    int w, h;
    if (!v->edit)
        return;
    settle(v);
    GetWindowTextA(v->edit, b, sizeof b);
    item_parts(v, v->edit_item, &p);
    GetClientRect(v->h, &c);
    if (v->type == LVS_ICON) {
        wrapped(v, b, &w, &h);
        w = imax(w + 6, 24);
        h += 4;
        MoveWindow(v->edit, (p.icon.left + p.icon.right) / 2 + 1 - w / 2, p.label.top - 1, w, h, TRUE);
        return;
    }
    w = imax(text_width(v, b) + 14, 32);
    int x = p.label.left + 1;
    MoveWindow(v->edit, x, p.label.top - 1, imax(8, imin(w, c.right + 2 - x)), v->texth + 4, TRUE);
}

/* Ends the edit. LVN_ENDLABELEDIT has the text if it is to be saved and
 * is another one; the answer TRUE makes it the label. */
static void end_edit(struct lv *v, int save)
{
    HWND e = v->edit;
    if (!e || v->ending)
        return;
    v->ending = 1;
    int i = v->edit_item, had = GetFocus() == e;
    char b[TEXT_MAX];
    b[0] = 0;
    GetWindowTextA(e, b, sizeof b);
    if (v->edit_text && !strcmp_(b, v->edit_text))
        save = 0;
    NMLVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = LVIF_TEXT;
    d.item.iItem = i;
    d.item.pszText = save ? b : NULL;
    d.item.cchTextMax = save ? TEXT_MAX : 0;
    d.item.lParam = item_lp(v, i);
    LRESULT ok = dispnotify(v, LVN_ENDLABELEDITA, &d);  /* the box is still there */
    v->edit = NULL;
    mem_free(v->edit_text);
    v->edit_text = NULL;
    if (save && ok && !v->dead && v->it && i < v->n && v->it[i].text != CB_TEXT) {
        LVITEMA li;
        memset(&li, 0, sizeof li);
        li.mask = LVIF_TEXT;
        li.iItem = i;
        li.pszText = b;
        set_item(v, &li);
    }
    /* the label is drawn, then the focus comes back unless it went
     * elsewhere */
    if (!v->dead) {
        SetWindowPos(e, NULL, 0, 0, 0, 0,    /* ShowWindow would move the focus already */
                     SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateWindow(v->h);
    }
    if (had && !v->dead && (GetFocus() == e || !GetFocus()))
        SetFocus(v->h);
    if (IsWindow(e))
        DestroyWindow(e);
    v->ending = 0;
}

/* The edit class's own procedure (GWL_USERDATA belongs to the program,
 * which may subclass the box, too). */
static WNDPROC edit_old;

static LRESULT WINAPI edit_sub(HWND e, UINT m, WPARAM wp, LPARAM lp)
{
    HWND h = GetParent(e);
    struct lv *v = h ? DATA(h) : NULL;
    if (m == WM_GETDLGCODE)
        return DLGC_WANTALLKEYS | DLGC_WANTARROWS;
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE) && v && v->edit == e) {
        end_edit(v, wp == VK_RETURN);
        return 0;
    }
    if (m == WM_CHAR && (wp == '\r' || wp == '\n' || wp == 27))
        return 0;
    return CallWindowProcA(edit_old, e, m, wp, lp);
}

static HWND edit_label(struct lv *v, int i)
{
    if (i < 0 || i >= v->n) {
        end_edit(v, 0);
        return NULL;
    }
    int had = v->edit != NULL;
    end_edit(v, 1);
    if (i >= v->n || (!had && GetFocus() != v->h))
        return NULL;                /* only a list with the focus edits */
    if ((raw_state(v, i) & (SEL | FOC)) != (SEL | FOC))
        select_only(v, i);
    ensure_visible(v, i, 0);
    char b[TEXT_MAX];
    int large = v->type == LVS_ICON;
    HWND e = CreateWindowExA(0, "Edit", item_text(v, i, 0, b), WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL | (large ? ES_MULTILINE | ES_CENTER | ES_AUTOVSCROLL : 0),
                             0, 0, 0, 0, v->h, NULL, cc_inst, NULL);
    if (!e)
        return NULL;
    SetWindowLongA(e, GWL_STYLE, GetWindowLongA(e, GWL_STYLE) | WS_BORDER);
    SendMessageA(e, WM_SETFONT, (WPARAM)list_font(v), FALSE);
    SendMessageA(e, EM_LIMITTEXT, TEXT_MAX, 0);
    edit_old = (WNDPROC)SetWindowLongA(e, GWL_WNDPROC, (LONG)edit_sub);
    if (v->hdr)
        SetWindowPos(e, v->hdr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    v->edit = e;
    v->edit_item = i;
    NMLVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = LVIF_TEXT;
    d.item.iItem = i;
    d.item.state = raw_state(v, i);
    d.item.lParam = item_lp(v, i);
    char t[TEXT_MAX];
    strncpy_(t, item_text(v, i, 0, b), sizeof t);
    d.item.pszText = t;
    d.item.cchTextMax = TEXT_MAX;
    if (dispnotify(v, LVN_BEGINLABELEDITA, &d) || v->edit != e) {
        if (v->edit == e) {
            v->edit = NULL;
            DestroyWindow(e);
        }
        return NULL;
    }
    GetWindowTextA(e, t, sizeof t); /* the parent may have set another */
    v->edit_text = cc_strdup(t);
    fit_edit(v);
    ShowWindow(e, SW_SHOW);
    SetFocus(e);
    if (v->edit != e)
        return NULL;
    SendMessageA(e, EM_SETSEL, 0, -1);
    return e;
}

/* ------------------------------------------------------------- mouse */

#define EDIT_TIMER 1

static int down(int vk) { return GetKeyState(vk) < 0; }

/* A button is down: waits until it is up (0) or the mouse has moved far
 * enough to drag (1). */
static int drags(struct lv *v, int right, int x, int y)
{
    HWND h = v->h;
    int dx = GetSystemMetrics(SM_CXDRAG), dy = GetSystemMetrics(SM_CYDRAG), vk = right ? VK_RBUTTON : VK_LBUTTON;
    SetCapture(h);
    for (;;) {
        MSG m;
        if (!PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            /* an up that went elsewhere must not stop the program */
            if (MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT) == WAIT_TIMEOUT && GetAsyncKeyState(vk) >= 0)
                break;
            continue;
        }
        if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (m.hwnd == h && (m.message == WM_LBUTTONUP || m.message == WM_RBUTTONUP || m.message == WM_LBUTTONDOWN || m.message == WM_RBUTTONDOWN))
            break;
        if (m.hwnd == h && m.message == WM_MOUSEMOVE) {
            int mx = GET_X_LPARAM_(m.lParam), my = GET_Y_LPARAM_(m.lParam);
            if (mx < x - dx || mx > x + dx || my < y - dy || my > y + dy) {
                ReleaseCapture();
                return 1;
            }
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
        if (v->dead || GetCapture() != h)
            return 0;
    }
    ReleaseCapture();
    return 0;
}

static LRESULT click_notify(struct lv *v, UINT code, int i, int sub, int x, int y)
{
    NMITEMACTIVATE n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.iSubItem = sub;
    n.ptAction.x = x;
    n.ptAction.y = y;
    n.uKeyFlags = (down(VK_MENU) ? LVKF_ALT : 0) | (down(VK_CONTROL) ? LVKF_CONTROL : 0) | (down(VK_SHIFT) ? LVKF_SHIFT : 0);
    return v->dead ? 0 : cc_notify(v->h, code, &n.hdr);
}

/* What a press on an item selects. The others lose the selection only
 * at the release if the item had it: the press may drag them all. */
static void press(struct lv *v, int i, int right, int dbl)
{
    int multi = !(v->style & LVS_SINGLESEL);
    if (right) {
        if (raw_state(v, i) & SEL) {
            move_focus(v, i, SEL);
            v->mark = i;
        } else
            select_only(v, i);
    } else if (dbl) {
        return;                     /* the first click chose */
    } else if (down(VK_SHIFT) && multi) {
        select_range(v, i);
        move_focus(v, i, SEL);
    } else if (down(VK_CONTROL) && multi) {
        if (v->focus >= 0 && v->focus != i)
            lv_change(v, v->focus, 0, FOC);
        lv_change(v, i, ~raw_state(v, i) & SEL, SEL);
        lv_change(v, i, FOC, FOC);
        v->mark = i;
    } else if (raw_state(v, i) & SEL) {
        move_focus(v, i, SEL);
        v->mark = i;
    } else
        select_only(v, i);
}

static void click(struct lv *v, int x, int y, int dbl, int right)
{
    static const UINT codes[] = { NM_CLICK, NM_DBLCLK, NM_RCLICK, NM_RDBLCLK };
    HWND h = v->h;
    MSG m;
    UINT f, up = right ? WM_RBUTTONUP : WM_LBUTTONUP;
    int sub, i, had = GetFocus() == h, plain = (v->style & LVS_SINGLESEL) || (!down(VK_SHIFT) && !down(VK_CONTROL)), drag = 0;
    KillTimer(h, EDIT_TIMER);
    end_edit(v, 1);
    i = hit(v, x, y, &f, &sub, 0);
    int box = i >= 0 && f == LVHT_ONITEMSTATEICON && (v->exs & LVS_EX_CHECKBOXES);
    int outside = v->type != LVS_REPORT && f & (LVHT_ABOVE | LVHT_BELOW | LVHT_TOLEFT | LVHT_TORIGHT) && i < 0;
    int alone = i >= 0 && v->focus == i && v->selcount == 1 && (raw_state(v, i) & SEL);
    /* a press shows at once, unless the button is up again already */
    int quick = PeekMessageA(&m, h, up, up, PM_NOREMOVE);
    if (quick) {
        drag = drags(v, right, x, y);
        cc_notify(h, NM_RELEASEDCAPTURE, NULL);
    }
    if (!v->dead && i >= 0 && i < v->n && !box)
        press(v, i, right, dbl);
    else if (!v->dead && i < 0 && !outside && plain)
        deselect_all(v, -1);
    if (v->dead)
        return;
    if (GetFocus() != h)
        SetFocus(h);
    if (!quick) {
        drag = drags(v, right, x, y);
        if (!v->dead)
            cc_notify(h, NM_RELEASEDCAPTURE, NULL);
    }
    if (v->dead || i >= v->n)
        return;
    if (drag && i >= 0) {
        if (!box)
            lv_change(v, i, FOC | SEL, FOC | SEL);
        NMLISTVIEW n;
        memset(&n, 0, sizeof n);
        n.iItem = i;
        n.ptAction.x = x;
        n.ptAction.y = y;
        n.lParam = item_lp(v, i);
        cc_notify(h, right ? LVN_BEGINRDRAG : LVN_BEGINDRAG, &n.hdr);
        if (!right || v->dead)
            return;
    } else {
        if (i >= 0 && !right && !dbl && !box && plain)
            deselect_all(v, i);
        LRESULT no = !outside || dbl ? click_notify(v, codes[right * 2 + dbl], i, sub, x, y) : 0;
        if (v->dead || i >= v->n)
            return;
        if (box)
            toggle_check(v, i);
        else if (i >= 0 && !right && (v->exs & LVS_EX_ONECLICKACTIVATE ? !dbl : dbl))
            click_notify(v, LVN_ITEMACTIVATE, i, sub, x, y);
        else if (i >= 0 && !right && !dbl && plain && alone && had && f == LVHT_ONITEMLABEL && (v->style & LVS_EDITLABELS))
            SetTimer(h, EDIT_TIMER, GetDoubleClickTime(), NULL);
        if (v->dead || (right && no))
            return;
    }
    if (right) {
        POINT p = { x, y };
        ClientToScreen(h, &p);
        SendMessageA(cc_parent(h), WM_CONTEXTMENU, (WPARAM)h, MAKELPARAM(p.x, p.y));
    }
}

/* ---------------------------------------------------------- keyboard */

/* Where a key moves the focus to, -1: nowhere. */
static int key_target(struct lv *v, int vk, int cur)
{
    RECT c;
    int to, rows;
    settle(v);
    GetClientRect(v->h, &c);
    switch (vk) {
    case VK_UP: return step(v, cur, LVNI_ABOVE);
    case VK_DOWN: return step(v, cur, LVNI_BELOW);
    case VK_LEFT: return step(v, cur, LVNI_TOLEFT);
    case VK_RIGHT: return step(v, cur, LVNI_TORIGHT);
    case VK_HOME: return 0;
    case VK_END:
        to = v->n - 1;
        if (icons(v) && v->it) {    /* the lowest */
            to = v->type == LVS_ICON ? cur : 0;
            for (int i = 0; i < v->n; i++)
                if (v->it[i].y > v->it[to].y || (v->type == LVS_SMALLICON && v->it[i].y == v->it[to].y))
                    to = i;
            if (v->type == LVS_ICON && to == cur)
                return -1;
        }
        return to;
    }
    int next = vk == VK_NEXT;
    if (v->type == LVS_REPORT) {    /* the edge of what is seen, then a page on */
        rows = imax(1, report_rows(v));
        int edge = next ? imin(v->top + rows - 1, v->n - 1) : v->top;
        if (next ? cur < edge : cur > edge)
            return edge;
        return imax(0, imin(v->n - 1, cur + (next ? 1 : -1) * imax(1, rows - 1)));
    }
    if (v->type == LVS_LIST) {
        rows = list_rows(v) * imax(1, c.right / imax(v->colw, 1));
        /* as many columns as there are */
        for (int col = list_rows(v); rows > 0; rows -= col) {
            to = cur + (next ? rows : -rows);
            if (to >= 0 && to < v->n)
                return to;
        }
        return cur;
    }
    struct grid g = grid(v);
    rows = c.bottom / g.sy;
    if (v->od)
        return imax(0, imin(cur + (next ? rows - 1 : 1 - rows) * g.n, v->n - 1));
    for (to = cur; rows-- > 0 || to == cur;) {
        int n = step(v, to, next ? LVNI_BELOW : LVNI_ABOVE);
        if (n < 0)
            break;
        to = n;
    }
    return to;
}

static void key(struct lv *v, int vk, LPARAM lp)
{
    NMLVKEYDOWN k;
    memset(&k, 0, sizeof k);
    k.wVKey = (WORD)vk;
    (void)lp;
    KillTimer(v->h, EDIT_TIMER);
    cc_notify(v->h, LVN_KEYDOWN, &k.hdr);
    int ctrl = down(VK_CONTROL), multi = !(v->style & LVS_SINGLESEL), shift = down(VK_SHIFT), to = 0;
    if (v->dead)
        return;
    switch (vk) {
    case VK_SPACE:
        if (v->focus < 0)
            return;
        if (ctrl) {
            lv_change(v, v->focus, ~raw_state(v, v->focus) & SEL, SEL);
            v->mark = v->focus;
        } else if (shift)
            select_range(v, v->focus);
        if (v->exs & LVS_EX_CHECKBOXES)
            toggle_check(v, v->focus);
        return;
    case VK_RETURN:
        cc_notify(v->h, NM_RETURN, NULL);
        if (v->focus >= 0 && !v->dead)
            click_notify(v, LVN_ITEMACTIVATE, v->focus, 0, 0, 0);
        return;
    case VK_ADD:
        for (int c = 0; ctrl && v->type == LVS_REPORT && c < v->ncol; c++)
            set_col_width(v, c, LVSCW_AUTOSIZE);
        return;
    case VK_LEFT: case VK_RIGHT:
        if (v->type == LVS_REPORT)
            SendMessageA(v->h, WM_HSCROLL, vk == VK_LEFT ? SB_LINELEFT : SB_LINERIGHT, 0);
    case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
        break;
    default:
        return;
    }
    if (!v->n || v->dead)
        return;
    if (v->focus >= 0 || (v->od && icons(v)))
        to = key_target(v, vk, imax(v->focus, 0));
    if (to < 0 && v->od && icons(v))
        to = v->focus;              /* selected anew */
    if (to < 0 || to >= v->n)
        return;
    if (shift && multi) {
        select_range(v, to);
        move_focus(v, to, 0);
    } else if (ctrl && multi)
        move_focus(v, to, 0);
    else
        select_only(v, to);
    ensure_visible(v, to, 0);
}

/* A letter: the next item that starts with it. */
static void letter(struct lv *v, int ch)
{
    char s[2] = { (char)ch, 0 };
    LVFINDINFOA f = { LVFI_PARTIAL | LVFI_STRING | LVFI_WRAP, s, 0, { 0, 0 }, 0 };
    if (ch <= ' ' || !v->n)
        return;
    int i = find_item(v, v->od ? imax(0, (v->focus + 1) % v->n) : v->focus, &f);
    if (i >= 0 && i < v->n) {
        select_only(v, i);
        ensure_visible(v, i, 0);
    }
}

/* ------------------------------------------- messages with a Unicode text */

static LRESULT with_wide(struct lv *v, UINT m, WPARAM wp, LPARAM lp)
{
    static const UINT ansi[][2] = { { LVM_GETITEMW, LVM_GETITEMA }, { LVM_SETITEMW, LVM_SETITEMA }, { LVM_INSERTITEMW, LVM_INSERTITEMA },
        { LVM_GETITEMTEXTW, LVM_GETITEMTEXTA }, { LVM_SETITEMTEXTW, LVM_SETITEMTEXTA }, { LVM_FINDITEMW, LVM_FINDITEMA },
        { LVM_GETSTRINGWIDTHW, LVM_GETSTRINGWIDTHA }, { LVM_GETCOLUMNW, LVM_GETCOLUMNA }, { LVM_SETCOLUMNW, LVM_SETCOLUMNA },
        { LVM_INSERTCOLUMNW, LVM_INSERTCOLUMNA } };
    union {
        LVITEMA i;
        LVCOLUMNA c;
        LVFINDINFOA f;
    } a;
    char b[TEXT_MAX];
    char **text = NULL;
    int size = 0, max = 0, get = m == LVM_GETITEMW || m == LVM_GETITEMTEXTW || m == LVM_GETCOLUMNW, k = 0;
    while (ansi[k][0] != m)
        k++;
    if (!lp)
        return SendMessageA(v->h, ansi[k][1], wp, 0);
    switch (m) {
    case LVM_GETSTRINGWIDTHW:
        WideCharToMultiByte(CP_ACP, 0, (WCHAR *)lp, -1, b, sizeof b, NULL, NULL);
        return SendMessageA(v->h, ansi[k][1], wp, (LPARAM)b);
    case LVM_GETCOLUMNW: case LVM_SETCOLUMNW: case LVM_INSERTCOLUMNW:
        /* the fields past iSubItem are there only if the mask says so */
        size = ((LVCOLUMNA *)lp)->mask & (LVCF_IMAGE | LVCF_ORDER) ? sizeof a.c : (int)offsetof(LVCOLUMNA, iImage);
        memcpy(&a, (void *)lp, size);
        text = a.c.mask & LVCF_TEXT ? &a.c.pszText : NULL;
        max = a.c.cchTextMax;
        a.c.cchTextMax = sizeof b;
        break;
    case LVM_FINDITEMW:
        memcpy(&a, (void *)lp, sizeof a.f);
        text = a.f.flags & LVFI_PARAM ? NULL : (char **)&a.f.psz;
        break;
    default:
        size = ((LVITEMA *)lp)->mask & LVIF_INDENT || m == LVM_GETITEMTEXTW || m == LVM_SETITEMTEXTW ? sizeof a.i : (int)offsetof(LVITEMA, iIndent);
        memcpy(&a, (void *)lp, (int)offsetof(LVITEMA, iIndent));
        if (size == sizeof a.i && m != LVM_GETITEMTEXTW && m != LVM_SETITEMTEXTW)
            a.i.iIndent = ((LVITEMA *)lp)->iIndent;
        text = m == LVM_GETITEMTEXTW || m == LVM_SETITEMTEXTW || (a.i.mask & LVIF_TEXT) ? &a.i.pszText : NULL;
        max = a.i.cchTextMax;
        a.i.cchTextMax = get && max <= 0 ? 0 : sizeof b;
    }
    WCHAR *w = text ? (WCHAR *)*text : NULL;
    if (w && w != LPSTR_TEXTCALLBACKW) {
        b[0] = 0;
        if (!get)
            WideCharToMultiByte(CP_ACP, 0, w, -1, b, sizeof b, NULL, NULL);
        *text = b;
    }
    LRESULT r = SendMessageA(v->h, ansi[k][1], wp, (LPARAM)&a);
    if (!get)
        return r;
    if (text) {
        if (*text == b && r && w && max > 0) {
            WCHAR t[TEXT_MAX];
            MultiByteToWideChar(CP_ACP, 0, b, -1, t, TEXT_MAX);
            int n = 0;
            while (n < max - 1 && t[n])
                w[n] = t[n], n++;
            w[n] = 0;
            if (m == LVM_GETITEMTEXTW)
                r = n;
        }
        if (*text == b)
            *text = (char *)w;
    }
    if (m == LVM_GETITEMTEXTW)
        return r;
    if (m == LVM_GETCOLUMNW) {
        a.c.cchTextMax = max;
        memcpy((void *)lp, &a, size);
    } else {
        a.i.cchTextMax = max;
        memcpy((void *)lp, &a, (int)offsetof(LVITEMA, iIndent));
        if (size == sizeof a.i)
            ((LVITEMA *)lp)->iIndent = a.i.iIndent;
    }
    return r;
}

/* ---------------------------------------------------------- questions */

static int item_rect(struct lv *v, int i, RECT *r)
{
    struct parts p;
    if (!r || i < 0 || i >= v->n)
        return FALSE;
    int code = r->left;
    settle(v);
    item_parts(v, i, &p);
    *r = code == LVIR_ICON ? p.icon : code == LVIR_LABEL ? p.label : code == LVIR_SELECTBOUNDS ? p.sel : p.bounds;
    return code >= LVIR_BOUNDS && code <= LVIR_SELECTBOUNDS;
}

/* Row i may be any from -1 on; r->top is the column. */
static int sub_rect(struct lv *v, int i, RECT *r)
{
    struct parts p;
    if (!r || v->type != LVS_REPORT)
        return FALSE;
    int sub = r->top, code = r->left;
    settle(v);
    item_parts(v, i, &p);
    if (sub < 1) {
        if (i < 0 || i >= v->n)
            return FALSE;
        *r = code == LVIR_ICON ? p.icon : code == LVIR_LABEL ? p.label : code == LVIR_SELECTBOUNDS ? p.sel : p.bounds;
        return code != LVIR_SELECTBOUNDS || !sub;
    }
    RECT c = { 0, 0, 0, 0 };
    if (v->hdr)
        SendMessageA(v->hdr, HDM_GETITEMRECT, sub, (LPARAM)&c);
    int x = c.left + v->hdrpos - v->hpos;
    SetRect(r, x, p.bounds.top, code == LVIR_ICON ? x + v->sx : x + c.right - c.left, p.bounds.bottom);
    return TRUE;
}

static LRESULT hit_test(struct lv *v, LVHITTESTINFO *t, int subs)
{
    int sub;
    UINT f;
    if (!t)
        return -1;
    int i = hit(v, t->pt.x, t->pt.y, &f, &sub, subs);
    if (subs)
        t->iSubItem = sub;
    t->flags = f;
    return t->iItem = i;
}

static int count_per_page(struct lv *v)
{
    RECT c;
    settle(v);
    GetClientRect(v->h, &c);
    if (v->type == LVS_REPORT)
        return report_rows(v);
    if (v->type == LVS_LIST)
        return v->style & LVS_NOSCROLL ? 0 : list_rows(v) * (c.right / imax(v->colw, 1));
    return v->n;
}

/* ----------------------------------------------------------- settings */

static LRESULT set_images(struct lv *v, int which, HIMAGELIST l)
{
    if (which < 0 || which > 2)
        return 0;
    HIMAGELIST o = v->il[which];
    int sx = v->sx;
    v->il[which] = l;
    if (which == LVSIL_SMALL && v->hdr)
        SendMessageA(v->hdr, HDM_SETIMAGELIST, 0, (LPARAM)l);
    metrics(v);
    if (which == LVSIL_SMALL && v->sx != sx && !v->colset) {
        v->colw = v->sx ? 128 + v->sx : 96;
        v->widest = 1;
    }
    touch(v);
    change_all(v);
    return (LRESULT)o;
}

static LRESULT set_ex_style(struct lv *v, DWORD mask, DWORD st)
{
    DWORD o = v->exs;
    v->exs = ((o & ~(mask ? mask : ~0u)) | (st & (mask ? mask : ~0u))) & ~(DWORD)(LVS_EX_REGIONAL | LVS_EX_MULTIWORKAREAS);
    if (v->exs & ~o & (LVS_EX_HEADERDRAGDROP | LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT))
        need_header(v);
    if ((v->exs ^ o) & LVS_EX_CHECKBOXES) {
        settle(v);
        HIMAGELIST was = v->il[LVSIL_STATE];
        if (v->exs & LVS_EX_CHECKBOXES) {
            v->il[LVSIL_STATE] = check_images(v);
            metrics(v);
            for (int i = 0; i < v->n && v->it; i++)
                lv_change(v, i, INDEXTOSTATEIMAGEMASK(1), LVIS_STATEIMAGEMASK);
        } else {
            v->il[LVSIL_STATE] = NULL;
            ImageList_Destroy(was);
        }
    }
    if (o != v->exs) {
        v->gap = 2;                 /* from the first extended style on */
        relayout(v);
    }
    return (LRESULT)o;
}

/* The number of items of a virtual list; else only room for them. */
static LRESULT set_count(struct lv *v, int n, UINT flags)
{
    if (n < 0 || !grow(v, n))
        return FALSE;
    if (!v->od)
        return TRUE;
    end_edit(v, 0);
    for (int i = n; i < v->n; i++)
        v->selcount -= (v->od[i] & SEL) != 0;
    for (int i = v->n; i < n; i++)
        v->od[i] = 0;
    int was = v->n;
    v->n = n;
    if (v->focus >= n)
        v->focus = -1;
    if (v->mark >= n)
        v->mark = n - 1;
    v->widest = 1;
    touch(v);
    if (!(flags & LVSICF_NOINVALIDATEALL) || n < was)
        change_all(v);
    if (!v->noredraw)
        settle(v);
    return TRUE;
}

/* The items keep their slots when those get another size. */
static void rescale(struct lv *v, const struct grid *from, int fromdx)
{
    struct grid to = grid(v);
    for (int i = 0; v->it && i < v->n; i++) {
        struct lvitem *it = &v->it[i];
        if (it->x == UNPLACED)
            continue;
        it->x = imod(it->x - fromdx, from->sx) * to.sx + icon_dx(v);
        it->y = imod(it->y, from->sy) * to.sy + (v->type == LVS_ICON ? 2 : 0);
    }
}

static void style_changed(struct lv *v, DWORD now)
{
    DWORD was = v->style, what = now ^ was;
    int type = v->type;
    v->style = now;
    if (!(what & (0xFFFF | WS_BORDER)))
        return;
    end_edit(v, 0);
    if ((now & LVS_TYPEMASK) != (DWORD)type)
        settle(v);
    struct grid from = grid(v);
    int fromdx = icon_dx(v);
    v->type = now & LVS_TYPEMASK;
    if (v->type != type) {
        v->top = v->hpos = v->ox = v->oy = 0;
        header_scroll(v);
        if (type == LVS_ICON || type == LVS_SMALLICON) {
            v->from = from;
            v->fromdx = fromdx;
            v->fromtype = type;
        }
        if (icons(v)) {             /* items keep their slots */
            if (v->type == LVS_SMALLICON)
                measure_columns(v);
            if (v->fromtype == LVS_SMALLICON)
                v->from.sx = v->colw;
            rescale(v, &v->from, v->fromdx);
        }
        if (v->type == LVS_REPORT && (now & WS_VISIBLE) && !(now & LVS_NOSCROLL))
            need_header(v);
    }
    if ((now & LVS_AUTOARRANGE) && ((what & LVS_AUTOARRANGE) || v->type != type))
        v->rearrange = 1;
    /* LVS_NOSORTHEADER is for the header's birth only */
    if (v->hdr && (what & LVS_NOCOLUMNHEADER))
        SetWindowLongA(v->hdr, GWL_STYLE, (LONG)((GetWindowLongA(v->hdr, GWL_STYLE) & ~HDS_HIDDEN) | (now & LVS_NOCOLUMNHEADER ? HDS_HIDDEN : 0)));
    if (what & LVS_NOLABELWRAP)
        forget_sizes(v);
    relayout(v);
    if (!v->noredraw)
        settle(v);
}

static LRESULT set_position(struct lv *v, int i, int x, int y)
{
    if (v->type == LVS_LIST || !v->it || i < 0 || i >= v->n)
        return FALSE;
    if (!icons(v))
        return TRUE;
    if (v->style & LVS_AUTOARRANGE) {
        settle(v);
        v->rearrange = 1;
    }
    if (!v->unplaced)
        redraw_item(v, i);
    /* items without a place yet get theirs around this one and its label */
    int lw, lh;
    v->follow = 1;
    v->items_ok = 0;
    v->it[i].x = x;
    v->it[i].y = y;
    if (v->type == LVS_ICON)
        icon_label(v, i, &lw, &lh);
    else
        label_width(v, i);
    touch(v);
    if (v->unplaced)
        change_all(v);
    else if (!v->rearrange) {
        settle(v);
        redraw_item(v, i);
    }
    return TRUE;
}

static HWND tool_tip(struct lv *v)
{
    if (!v->tip) {
        v->tip = CreateWindowExA(0, TOOLTIPS_CLASSA, NULL, WS_POPUP | TTS_NOPREFIX, 0, 0, 0, 0, v->h, NULL, cc_inst, NULL);
        TOOLINFOA t;
        memset(&t, 0, sizeof t);
        t.cbSize = sizeof t;
        t.uFlags = TTF_IDISHWND;
        t.hwnd = v->h;
        t.uId = (UINT_PTR)v->h;
        t.lpszText = LPSTR_TEXTCALLBACKA;
        if (v->tip)
            SendMessageA(v->tip, TTM_ADDTOOLA, 0, (LPARAM)&t);
    }
    return v->tip;
}

/* The header's notifications: what they change here, and of those that
 * concern the columns, on to the parent in its characters. */
static LRESULT from_header(struct lv *v, WPARAM wp, NMHEADERA *n)
{
    UINT code = n->hdr.code;
    HWND p = GetParent(v->h);
    HDITEMA *item = n->pitem;
    char b[TEXT_MAX];
    WCHAR *w = NULL;
    LRESULT r = 0;
    if (code <= HDN_ITEMCHANGINGW && code >= HDN_FIRST - 29)
        code += HDN_ITEMCHANGINGA - HDN_ITEMCHANGINGW;
    switch (code) {
    case HDN_BEGINTRACKA: case HDN_ITEMDBLCLICKA: case HDN_BEGINFILTEREDIT: case HDN_ENDFILTEREDIT: case NM_CUSTOMDRAW:
        return 0;
    case HDN_BEGINDRAG:
        if (!(v->exs & LVS_EX_HEADERDRAGDROP))
            return TRUE;
        break;
    case HDN_ITEMCHANGINGA: case HDN_ITEMCHANGEDA:
        if (item && !(item->mask & (HDI_WIDTH | HDI_ORDER))) {
            if (code == HDN_ITEMCHANGEDA)
                cols_changed(v);
            return 0;
        }
        break;
    case HDN_ITEMCLICKA:
        lvnotify(v, LVN_COLUMNCLICK, -1, n->iItem, 0, 0, 0, 0);
        break;
    case HDN_DIVIDERDBLCLICKA:
        set_col_width(v, n->iItem, LVSCW_AUTOSIZE);
        break;
    default:
        if (code < HDN_FIRST - 29 || code > HDN_FIRST)
            break;
        if (code == HDN_GETDISPINFOA || code < HDN_FILTERCHANGE)
            return 0;               /* newer ones */
    }
    if (code != n->hdr.code && !v->unicode) {
        n->hdr.code = code;
        if (item && (item->mask & HDI_TEXT) && item->pszText && item->pszText != LPSTR_TEXTCALLBACKA) {
            w = (WCHAR *)item->pszText;
            WideCharToMultiByte(CP_ACP, 0, w, -1, b, sizeof b, NULL, NULL);
            item->pszText = b;
        }
    }
    if (p && !v->dead)
        r = SendMessageA(p, WM_NOTIFY, wp, (LPARAM)n);
    if (w)
        item->pszText = (char *)w;
    if (v->dead)
        return r;
    if (code == HDN_ITEMCLICKA && GetFocus() != v->h)
        SetFocus(v->h);
    else if (code == HDN_ITEMCHANGEDA || code == HDN_ENDDRAG)
        cols_changed(v);
    return r;
}

/* -------------------------------------------------------- the window */

static LRESULT create(struct lv *v, const CREATESTRUCTA *cs)
{
    HWND h = v->h;
    v->style = (DWORD)cs->style;
    v->type = v->style & LVS_TYPEMASK;
    v->unicode = cc_notifyformat(h);
    metrics(v);
    if ((v->style & LVS_OWNERDRAWFIXED) && v->type == LVS_REPORT) {
        MEASUREITEMSTRUCT mi;
        memset(&mi, 0, sizeof mi);
        mi.CtlType = ODT_LISTVIEW;
        mi.CtlID = GetDlgCtrlID(h);
        mi.itemHeight = v->texth + 1;
        SendMessageA(GetParent(h), WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
        v->measured = v->rowh = imax((int)mi.itemHeight, 1);
    }
    if (v->type == LVS_REPORT && (v->style & WS_VISIBLE) && !(v->style & LVS_NOSCROLL))
        need_header(v);
    v->widest = v->dirty = 1;
    return ownerdata(v) && !grow(v, 1) ? -1 : 0;
}

static LRESULT message(struct lv *v, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i = (int)wp;
    switch (m) {
    case WM_CREATE:
        return create(v, (CREATESTRUCTA *)lp);
    case WM_DESTROY:
        end_edit(v, 0);
        if (!v->od)
            delete_all(v);
        if (v->tip)
            DestroyWindow(v->tip);
        break;
    case WM_STYLECHANGING:
        if (i == GWL_STYLE) {       /* a virtual list is made as one */
            STYLESTRUCT *ss = (STYLESTRUCT *)lp;
            ss->styleNew = (ss->styleNew & ~(DWORD)LVS_OWNERDATA) | (v->style & LVS_OWNERDATA);
        }
        return 0;
    case WM_STYLECHANGED:
        if (i == GWL_STYLE)
            style_changed(v, ((STYLESTRUCT *)lp)->styleNew);
        return 0;
    case WM_SHOWWINDOW:
        if (wp && v->type == LVS_REPORT && !(v->style & LVS_NOSCROLL))
            need_header(v);
        break;
    case WM_SIZE:
        if (v->settling)            /* our own scroll bar */
            return 0;
        set_header_height(v);
        if (v->style & LVS_AUTOARRANGE)
            v->rearrange = 1;
        touch(v);
        if (!v->noredraw)
            settle(v);
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(v, (HDC)wp);
        return 0;
    case WM_SETREDRAW:
        /* kept here: DefWindowProc would clear WS_VISIBLE */
        v->noredraw = !wp;
        if (wp)
            change_all(v);
        return 0;
    case WM_ERASEBKGND: {
        RECT c;
        if (v->noredraw)
            return TRUE;
        if (v->bk == CLR_NONE)
            return SendMessageA(GetParent(h), WM_ERASEBKGND, wp, lp);
        GetClientRect(h, &c);
        fill((HDC)wp, &c, v->bk);
        return TRUE;
    }
    case WM_SETFONT:
        v->font = (HFONT)wp;
        if (v->hdr)
            SendMessageA(v->hdr, WM_SETFONT, wp, lp);
        set_header_height(v);
        forget_sizes(v);
        metrics(v);
        v->widest = 1;
        touch(v);
        change_all(v);
        return 0;
    case WM_GETFONT:
        return (LRESULT)v->font;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        redraw_selection(v);
        if (m == WM_SETFOCUS && v->focus >= 0)
            lv_event(v, EVENT_OBJECT_FOCUS, v->focus + 1);
        cc_notify(h, m == WM_SETFOCUS ? NM_SETFOCUS : NM_KILLFOCUS, NULL);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_NOTIFYFORMAT:
        if (lp == NF_REQUERY) {
            v->unicode = cc_notifyformat(h);
            return v->unicode ? NFR_UNICODE : NFR_ANSI;
        }
        return NFR_UNICODE;         /* the header's question */
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        click(v, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDBLCLK, m == WM_RBUTTONDOWN || m == WM_RBUTTONDBLCLK);
        return 0;
    case WM_MOUSEMOVE:
        if ((v->exs & (LVS_EX_TRACKSELECT | LVS_EX_ONECLICKACTIVATE | LVS_EX_TWOCLICKACTIVATE)) && !v->tracking) {
            TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE | (v->exs & LVS_EX_TRACKSELECT ? TME_HOVER : 0), h, v->hover };
            v->tracking = TrackMouseEvent(&t);
        }
        return 0;
    case WM_MOUSELEAVE:
        v->tracking = 0;
        return 0;
    case WM_MOUSEHOVER: {
        UINT f;
        int sub;
        SendMessageA(cc_parent(h), WM_GETDLGCODE, 0, 0);
        int no = cc_notify(h, NM_HOVER, NULL) != 0;
        v->tracking = 0;
        if (no || v->dead || !(v->exs & (LVS_EX_TRACKSELECT | LVS_EX_ONECLICKACTIVATE | LVS_EX_TWOCLICKACTIVATE)))
            return 0;
        i = hit(v, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), &f, &sub, 0);
        if (i >= 0) {
            if (GetFocus() != h)
                SetFocus(h);
            press(v, i, 0, 0);
        }
        return 0;
    }
    case WM_KEYDOWN:
        key(v, i, lp);
        return 0;
    case WM_CHAR:
        letter(v, i);
        return 0;
    case WM_TIMER:
        if (wp != EDIT_TIMER)
            break;
        KillTimer(h, EDIT_TIMER);
        if (v->focus >= 0 && GetFocus() == h)
            edit_label(v, v->focus);
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        on_scroll(v, m == WM_VSCROLL ? SB_VERT : SB_HORZ, wp);
        return 0;
    case WM_MOUSEWHEEL: {
        int d = -(short)HIWORD(wp) * 3 / WHEEL_DELTA;
        settle(v);
        if (v->type == LVS_LIST)
            scroll_by(v, (d > 0) - (d < 0) ? (d > 0 ? v->colw : -v->colw) : 0, 0);
        else
            scroll_by(v, 0, d * (v->type == LVS_ICON ? spacing_y(v) / 2 : v->rowh));
        return 0;
    }
    case WM_NOTIFY:
        if (lp && v->hdr && ((NMHDR *)lp)->hwndFrom == v->hdr)
            return from_header(v, wp, (NMHEADERA *)lp);
        return 0;
    case WM_COMMAND:
        /* the label's box: it follows its text, and ends when it loses
         * the focus */
        if (v->edit && (HWND)lp == v->edit) {
            if (HIWORD(wp) == EN_KILLFOCUS)
                end_edit(v, 1);
            else if (HIWORD(wp) == EN_UPDATE)
                fit_edit(v);
        }
        return 0;

    case LVM_GETITEMW: case LVM_SETITEMW: case LVM_INSERTITEMW: case LVM_GETITEMTEXTW: case LVM_SETITEMTEXTW: case LVM_FINDITEMW:
    case LVM_GETSTRINGWIDTHW: case LVM_GETCOLUMNW: case LVM_SETCOLUMNW: case LVM_INSERTCOLUMNW:
        return with_wide(v, m, wp, lp);
    case LVM_SETUNICODEFORMAT: {
        LRESULT o = v->unicode;
        v->unicode = wp != 0;
        return o;
    }
    case LVM_GETUNICODEFORMAT: return v->unicode;
    case CCM_GETVERSION: return 0;

    case LVM_GETBKCOLOR: return (LRESULT)v->bk;
    case LVM_SETBKCOLOR: v->bk = (COLORREF)lp; return TRUE;
    case LVM_GETTEXTCOLOR: return (LRESULT)v->fg;
    case LVM_SETTEXTCOLOR: v->fg = (COLORREF)lp; return TRUE;
    case LVM_GETTEXTBKCOLOR: return (LRESULT)v->textbk;
    case LVM_SETTEXTBKCOLOR: v->textbk = (COLORREF)lp; return TRUE;
    case LVM_GETIMAGELIST: return wp < 3 ? (LRESULT)v->il[wp] : 0;
    case LVM_SETIMAGELIST: return set_images(v, i, (HIMAGELIST)lp);
    case LVM_GETCALLBACKMASK: return v->cbmask;
    case LVM_SETCALLBACKMASK: v->cbmask = (UINT)wp; return TRUE;
    case LVM_SETEXTENDEDLISTVIEWSTYLE: return set_ex_style(v, (DWORD)wp, (DWORD)lp);
    case LVM_GETEXTENDEDLISTVIEWSTYLE: return (LRESULT)v->exs;
    case LVM_GETHOTITEM: return v->hot;
    case LVM_SETHOTITEM: {
        int o = v->hot;
        if (i >= -1 && i < v->n)
            v->hot = i;
        return o;
    }
    case LVM_GETSELECTIONMARK: return v->mark;
    case LVM_SETSELECTIONMARK: {
        int o = v->mark;
        if (lp >= -1 && lp < v->n)
            v->mark = (int)lp;
        return o;
    }
    case LVM_GETHOVERTIME: return (LRESULT)v->hover;
    case LVM_SETHOVERTIME: {
        DWORD o = v->hover;
        v->hover = (DWORD)lp;
        return (LRESULT)o;
    }
    case LVM_GETHOTCURSOR: return (LRESULT)(v->hotcur ? v->hotcur : LoadCursorA(NULL, (LPCSTR)IDC_ARROW));
    case LVM_SETHOTCURSOR: {
        LRESULT o = message(v, h, LVM_GETHOTCURSOR, 0, 0);
        v->hotcur = (HCURSOR)lp;
        return o;
    }
    case LVM_GETTOOLTIPS: return (LRESULT)tool_tip(v);
    case LVM_SETTOOLTIPS: {
        HWND o = v->tip;
        v->tip = (HWND)wp;
        return (LRESULT)o;
    }

    case LVM_GETITEMCOUNT: return v->n;
    case LVM_SETITEMCOUNT: return set_count(v, i, (UINT)lp);
    case LVM_GETITEMA: return get_item(v, (LVITEMA *)lp);
    case LVM_SETITEMA: return set_item(v, (const LVITEMA *)lp);
    case LVM_INSERTITEMA: return insert_item(v, (const LVITEMA *)lp);
    case LVM_DELETEITEM: return delete_item(v, i);
    case LVM_DELETEALLITEMS: delete_all(v); all_gone(v); return TRUE;
    case LVM_SORTITEMS: case LVM_SORTITEMSEX: {
        int done = sort_items(v, (LPARAM)wp, (PFNLVCOMPARE)lp, m == LVM_SORTITEMSEX);
        lv_event(v, EVENT_OBJECT_REORDER, 0);
        return done;
    }
    case LVM_GETNEXTITEM: return next_item(v, i, LOWORD(lp));
    case LVM_FINDITEMA: return find_item(v, i, (const LVFINDINFOA *)lp);
    case LVM_GETSELECTEDCOUNT: return v->selcount;
    case LVM_GETITEMSTATE: return i >= 0 && i < v->n ? (LRESULT)item_state(v, i, (UINT)lp) : 0;
    case LVM_SETITEMSTATE: {
        const LVITEMA *li = (const LVITEMA *)lp;
        return !li ? FALSE : i == -1 ? change_every(v, li->state, li->stateMask) : lv_change(v, i, li->state, li->stateMask);
    }
    case LVM_GETITEMTEXTA: {
        const LVITEMA *li = (const LVITEMA *)lp;
        LVITEMA g;
        if (!li || !li->pszText || li->cchTextMax <= 0)
            return 0;
        g = *li;
        g.mask = LVIF_TEXT;
        g.iItem = i;
        return get_item(v, &g) ? (LRESULT)strlen(li->pszText) : 0;
    }
    case LVM_SETITEMTEXTA: {
        LVITEMA s;
        if (!lp)
            return FALSE;
        memset(&s, 0, sizeof s);
        s.mask = LVIF_TEXT;
        s.iItem = i;
        s.iSubItem = ((LVITEMA *)lp)->iSubItem;
        s.pszText = ((LVITEMA *)lp)->pszText;
        return set_item(v, &s);
    }
    case LVM_GETSTRINGWIDTHA: return text_width(v, (const char *)lp);

    case LVM_GETITEMRECT: return item_rect(v, i, (RECT *)lp);
    case LVM_GETSUBITEMRECT: return sub_rect(v, i, (RECT *)lp);
    case LVM_GETITEMPOSITION: {
        struct parts p;
        if (!lp || (icons(v) && (i < 0 || (!v->od && i >= v->n))))
            return FALSE;
        v->coldirty = 1;
        settle(v);
        item_parts(v, i, &p);
        /* in the icon views where it is before scrolling */
        ((POINT *)lp)->x = v->it && icons(v) ? v->it[i].x : p.icon.left;
        ((POINT *)lp)->y = v->it && icons(v) ? v->it[i].y : p.icon.top;
        return TRUE;
    }
    case LVM_SETITEMPOSITION: return set_position(v, i, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
    case LVM_SETITEMPOSITION32: return lp ? set_position(v, i, ((POINT *)lp)->x, ((POINT *)lp)->y) : FALSE;
    case LVM_ARRANGE:
        if (!icons(v))
            return FALSE;
        v->rearrange = v->follow = 1;
        touch(v);
        lv_event(v, EVENT_OBJECT_REORDER, 0);
        return TRUE;
    case LVM_HITTEST: case LVM_SUBITEMHITTEST: return hit_test(v, (LVHITTESTINFO *)lp, m == LVM_SUBITEMHITTEST);
    case LVM_ENSUREVISIBLE: return ensure_visible(v, i, (int)lp);
    case LVM_SCROLL: return scroll_by(v, i, (int)lp);
    case LVM_REDRAWITEMS:
        settle(v);
        for (int k = imax(i, 0); k <= (int)lp && k < v->n; k++)
            redraw_item(v, k);
        return TRUE;
    case LVM_UPDATE:
        if (i < 0 || i >= v->n)
            return FALSE;
        if (v->style & LVS_AUTOARRANGE)
            v->rearrange = 1;
        touch(v);
        redraw_item(v, i);
        return TRUE;
    case LVM_GETVIEWRECT: {
        RECT *r = (RECT *)lp;
        if (!r)
            return FALSE;
        settle(v);
        if (icons(v)) {
            RECT c;
            GetClientRect(h, &c);
            *r = view_rect(v, c.right, c.bottom);
            OffsetRect(r, -v->ox, -v->oy);
        } else
            SetRect(r, 0x7FFFFFFF, 0, 0, 0);
        return TRUE;
    }
    case LVM_GETORIGIN:
        if (!lp || !icons(v))
            return FALSE;
        settle(v);
        ((POINT *)lp)->x = v->ox;
        ((POINT *)lp)->y = v->oy;
        return TRUE;
    case LVM_GETTOPINDEX:
        settle(v);
        return v->type == LVS_REPORT ? v->top : v->type == LVS_LIST ? v->top * list_rows(v) : 0;
    case LVM_GETCOUNTPERPAGE: return count_per_page(v);
    case LVM_APPROXIMATEVIEWRECT: return approximate(v, i, lp);
    case LVM_GETITEMSPACING:
        if (wp)
            settle(v);
        return wp ? MAKELONG(v->colw, v->rowh) : MAKELONG(spacing_x(v), spacing_y(v));
    case LVM_SETICONSPACING: {
        LRESULT o = MAKELONG(spacing_x(v), spacing_y(v));
        if (lp == -1)
            v->spx = v->spy = 0;
        else {
            v->spx = LOWORD(lp) ? LOWORD(lp) : v->spx;
            v->spy = HIWORD(lp) ? HIWORD(lp) : v->spy;
        }
        /* labels wrapped already stay as they are */
        if (v->type == LVS_ICON && (v->style & LVS_AUTOARRANGE))
            v->rearrange = 1;
        touch(v);
        change_all(v);
        return o;
    }

    case LVM_GETHEADER: return (LRESULT)v->hdr;
    case LVM_GETCOLUMNA: return get_col(v, i, (LVCOLUMNA *)lp);
    case LVM_SETCOLUMNA: return set_col(v, i, (const LVCOLUMNA *)lp);
    case LVM_INSERTCOLUMNA: return insert_col(v, i, (const LVCOLUMNA *)lp);
    case LVM_DELETECOLUMN: return delete_col(v, i);
    case LVM_GETCOLUMNWIDTH:
        if (v->type == LVS_LIST) {
            settle(v);
            return v->colw;
        }
        return i >= 0 && i < v->ncol ? col_width(v, i) : 0;
    case LVM_SETCOLUMNWIDTH: return set_col_width(v, i, (short)LOWORD(lp));
    case LVM_SETCOLUMNORDERARRAY: case LVM_GETCOLUMNORDERARRAY: {
        LRESULT r = v->hdr ? SendMessageA(v->hdr, m == LVM_SETCOLUMNORDERARRAY ? HDM_SETORDERARRAY : HDM_GETORDERARRAY, wp, lp) : 0;
        if (m == LVM_SETCOLUMNORDERARRAY)
            cols_changed(v);
        return r;
    }

    case LVM_EDITLABELA: return (LRESULT)edit_label(v, i);
    case LVM_EDITLABELW: return (LRESULT)edit_label(v, i);
    case LVM_GETEDITCONTROL: return (LRESULT)v->edit;
    case LVM_CREATEDRAGIMAGE: return (LRESULT)drag_image(v, i, (POINT *)lp);
    case LVM_GETISEARCHSTRINGA: case LVM_SETWORKAREAS: case LVM_GETWORKAREAS: case LVM_GETNUMBEROFWORKAREAS:
    case LVM_GETBKIMAGEA:
        return 0;
    case LVM_SETBKIMAGEA: {
        /* not shown, and answered FALSE; but the bitmap is the list's now */
        const LVBKIMAGEA *b = (const LVBKIMAGEA *)lp;
        HBITMAP was = v->bkbmp;
        if (!b)
            return FALSE;
        v->bkbmp = (b->ulFlags & LVBKIF_SOURCE_MASK) == LVBKIF_SOURCE_HBITMAP ? b->hbm : NULL;
        if (was)
            DeleteObject(was);
        return FALSE;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

LRESULT WINAPI listview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct lv *v = DATA(h);
    if (m == WM_NCCREATE && !v) {
        v = mem_alloc(sizeof *v);
        if (!v)
            return FALSE;
        v->h = h;
        v->focus = v->mark = v->hot = -1;
        v->bk = GetSysColor(COLOR_WINDOW);
        v->fg = v->textbk = CLR_DEFAULT;
        v->hover = HOVER_DEFAULT;
        v->colw = 96;
        SET_DATA(h, v);
        return DefWindowProcA(h, m, wp, lp);
    }
    if (!v)
        return DefWindowProcA(h, m, wp, lp);
    v->busy++;
    LRESULT r = message(v, h, m, wp, lp);
    if (m == WM_NCDESTROY) {
        v->dead = 1;
        SET_DATA(h, NULL);
    }
    if (--v->busy == 0 && v->dead) {
        for (int i = 0; v->it && i < v->n; i++)
            free_item(&v->it[i]);
        mem_free(v->it);
        mem_free(v->od);
        mem_free(v->col);
        mem_free(v->edit_text);
        if (v->bkbmp)
            DeleteObject(v->bkbmp);
        for (int i = 0; i < 3; i++)
            if (v->il[i] && (!(v->style & LVS_SHAREIMAGELISTS) || (i == LVSIL_STATE && (v->exs & LVS_EX_CHECKBOXES))))
                ImageList_Destroy(v->il[i]);
        mem_free(v);
    }
    return r;
}
