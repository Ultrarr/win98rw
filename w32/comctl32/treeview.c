/* COMCTL32.DLL for win98rw: the tree view (SysTreeView32).
 *
 * Items are nodes linked to their parent, children and siblings; an
 * HTREEITEM is the node's address. The visible rows are the expanded part
 * of the tree, scrolled a row at a time down and a pixel at a time across.
 *
 * The rules here are those of Windows 98 SE, taken from what its control
 * answers and sends (tests/guitest/commctl.c, docs/testing/win32.md "Common
 * controls"):
 * - a row is the font's height and 3, or the image's height and 1, even
 *   unless TVS_NONEVENHEIGHT; the label's box is the text's width and 4;
 * - TVS_LINESATROOT gives the root items a cell only with lines or buttons;
 * - opening an item by TVM_EXPAND is told once (TVIS_EXPANDEDONCE), by the
 *   mouse, the keyboard, a selection or TVS_SINGLEEXPAND every time;
 * - the selection inside a branch that TVM_EXPAND closes moves up unsaid;
 * - an item without TVIF_CHILDREN has a button once it has children, one
 *   with it has what the program said.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define CB_TEXT ((char *)1)
#define KIDS_AUTO 0x7FFFFFFF            /* cChildren never given: 1 with a child */
#define MAXTEXT 260
#define EDIT_TIMER 1
#ifndef TVIS_EXPANDPARTIAL
#define TVIS_EXPANDPARTIAL 0x80
#endif

/* Programs look into an item: the first three links and the label's width
 * are where Windows 98 has them. */
struct node {
    struct node *parent, *next, *child;
    struct node *prev, *last;           /* last: its last child */
    struct tv *owner;                   /* the tree it is in; NULL once deleted */
    WORD state, width;                  /* width of the label's box, 0 = not measured */
    char *text;
    int image, selimage, kids;
    LPARAM lp;
};
struct tv {
    struct node root;
    int count;
    struct node *sel, *drop, *mark;
    int mark_after;
    int top, x;                         /* first row shown, pixels scrolled across */
    int rows, across, stale;            /* rows open, widest of them; stale: count again */
    int rowh, own_rowh, texth, indent, cell;
    HIMAGELIST il, sil, checks;
    HFONT font, bold;
    COLORREF bk, fg, line, mark_color;
    int in_scroll, no_redraw, unicode, version;
    int scroll_time;
    HWND tip, edit;
    struct node *edited, *tipped;
    int ending;                         /* the label's edit box is going away */
    WNDPROC edit_proc;
    char typed[MAXTEXT];
    int ntyped;
    DWORD typed_at;
};

static struct node *item(HTREEITEM i)
{
    struct node *n = (struct node *)i;
    return (u32)n > 0xFFFF && (u32)n < 0xFFFF0000 && !((u32)n & 3) && !IsBadReadPtr(n, sizeof *n) && n->owner ? n : NULL;
}
/* the item behind a handle a program gave, NULL when it is not one of this
 * tree's: an item it deleted, TVI_* constants, any other number */
static struct node *mine(struct tv *t, HTREEITEM i)
{
    struct node *n = item(i);
    return n && n->owner == t ? n : NULL;
}
#define N(p) mine(t, (HTREEITEM)(p))
/* the program can destroy the window in any notification */
#define ALIVE() (DATA(h) == t)
/* A WinEvent of item n, NULL: of none; FALSE when the item is gone after it. */
static int tv_event(HWND h, struct tv *t, DWORD event, struct node *n)
{
    cc_event(event, h, (LONG)n);
    return ALIVE() && (!n || n == &t->root || N(n));
}
/* n is the selected item now */
static int selected_event(HWND h, struct tv *t, struct node *n)
{
    return tv_event(h, t, EVENT_OBJECT_FOCUS, n) && tv_event(h, t, EVENT_OBJECT_SELECTION, n);
}
static int is_root_item(HTREEITEM i) { return i == TVI_ROOT || !i; }
static DWORD style(HWND h) { return (DWORD)GetWindowLongA(h, GWL_STYLE); }

/* ----------------------------------------------------- what is asked for */

/* Asks the parent for what an item leaves to it (LPSTR_TEXTCALLBACK,
 * I_IMAGECALLBACK, I_CHILDRENCALLBACK). FALSE when the item is gone. */
static int ask(HWND h, struct node *n, UINT mask, char *buf, int len, TVITEMA *it)
{
    struct tv *t = n->owner;
    NMTVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = mask;
    d.item.hItem = (HTREEITEM)n;
    d.item.state = n->state;
    d.item.lParam = n->lp;
    if (mask & TVIF_TEXT) {
        d.item.pszText = buf;
        d.item.cchTextMax = len;
        if (len > 0)
            buf[0] = 0;
    }
    cc_notify(h, TVN_GETDISPINFOA, &d.hdr);
    if (!ALIVE() || !N(n))
        return FALSE;
    if (d.item.mask & TVIF_STATE)
        n->state = (WORD)((n->state & ~d.item.stateMask) | (d.item.state & d.item.stateMask));
    if ((mask & TVIF_TEXT) && len > 0) {
        const char *s = d.item.pszText;
        char a[MAXTEXT];
        if (d.hdr.code == TVN_GETDISPINFOW && s) {  /* answered in Unicode, and says so */
            a[0] = 0;
            WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)s, -1, a, sizeof a - 1, NULL, NULL);
            a[sizeof a - 1] = 0;
            s = a;
        }
        if (!s || s == LPSTR_TEXTCALLBACKA)
            buf[0] = 0;
        else if (s != buf)
            strncpy_(buf, s, (unsigned)len);
        buf[len - 1] = 0;
    }
    if (d.item.mask & TVIF_DI_SETITEM) {        /* the answer is the item's from now on */
        if (mask & TVIF_IMAGE)
            n->image = d.item.iImage;
        if (mask & TVIF_SELECTEDIMAGE)
            n->selimage = d.item.iSelectedImage;
        if (mask & TVIF_CHILDREN)
            n->kids = d.item.cChildren;
        if (mask & TVIF_TEXT)
            n->text = cc_strdup(buf);
    }
    d.item.mask = mask;
    *it = d.item;
    return TRUE;
}

/* the item's text, in buf when the parent has it; NULL when the item is gone */
static const char *node_text(HWND h, struct node *n, char *buf, int len)
{
    TVITEMA it;
    if (n->text != CB_TEXT)
        return n->text ? n->text : "";
    return ask(h, n, TVIF_TEXT, buf, len, &it) ? buf : NULL;
}

/* -1 when the item is gone */
static int node_kids(HWND h, struct node *n)
{
    TVITEMA it;
    if (n->kids == KIDS_AUTO)
        return n->child != NULL;
    if (n->kids != I_CHILDRENCALLBACK)
        return n->kids != 0;
    return !ask(h, n, TVIF_CHILDREN, NULL, 0, &it) ? -1 : it.cChildren != 0;
}

/* ------------------------------------------------------------- the rows */

static int depth(const struct node *n)
{
    int d = 0;
    for (const struct node *p = n->parent; p && p->parent; p = p->parent)
        d++;
    return d;
}

/* the next row below n in the expanded tree */
static struct node *next_visible(struct node *n)
{
    if (n->child && (n->state & TVIS_EXPANDED))
        return n->child;
    for (; n && n->parent; n = n->parent)
        if (n->next)
            return n->next;
    return NULL;
}

static struct node *last_row(struct node *n)
{
    while (n->last && (n->state & TVIS_EXPANDED))
        n = n->last;
    return n;
}

static struct node *prev_visible(struct node *n)
{
    if (n->prev)
        return last_row(n->prev);
    return n->parent->parent ? n->parent : NULL;
}

static int is_visible(const struct node *n)
{
    for (const struct node *p = n->parent; p && p->parent; p = p->parent)
        if (!(p->state & TVIS_EXPANDED))
            return 0;
    return 1;
}

static int row_of(struct tv *t, const struct node *n)
{
    int r = 0;
    for (struct node *c = t->root.child; c; c = next_visible(c), r++)
        if (c == n)
            return r;
    return -1;
}

static struct node *node_at_row(struct tv *t, int row)
{
    struct node *c = t->root.child;
    if (row < 0)
        return NULL;
    while (c && row-- > 0)
        c = next_visible(c);
    return c;
}

static int page(HWND h, struct tv *t)
{
    RECT c;
    GetClientRect(h, &c);
    return c.bottom / imax(t->rowh, 1);
}

/* ------------------------------------------------------------- the places */

static HFONT node_font(struct tv *t, const struct node *n)
{
    HFONT f = t->font ? t->font : cc_font();
    if (!(n->state & TVIS_BOLD))
        return f;
    if (!t->bold) {
        LOGFONTA lf;
        if (GetObjectA(f, sizeof lf, &lf)) {
            lf.lfWeight = FW_BOLD;
            t->bold = CreateFontIndirectA(&lf);
        }
    }
    return t->bold ? t->bold : f;
}

static void set_width(HDC dc, struct node *n, const char *s)
{
    SIZE z = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &z);
    n->width = (WORD)imin(z.cx + 4, 0xFFFF);
}

static void measure(HWND h, struct node *n)
{
    struct tv *t = n->owner;
    char buf[MAXTEXT];
    const char *s = node_text(h, n, buf, sizeof buf);
    if (!s)
        return;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, node_font(t, n));
    set_width(dc, n, s);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
}

static int at_root(HWND h)
{
    DWORD st = style(h);
    return (st & TVS_LINESATROOT) && (st & (TVS_HASLINES | TVS_HASBUTTONS));
}

static int state_width(const struct tv *t, const struct node *n)
{
    int cx = 0, cy;
    if (t->sil && (n->state & TVIS_STATEIMAGEMASK))
        ImageList_GetIconSize(t->sil, &cx, &cy);
    return cx;
}

static int image_width(const struct tv *t)
{
    int cx = 0, cy;
    if (!t->il)
        return 0;
    ImageList_GetIconSize(t->il, &cx, &cy);
    return cx + 3;
}

/* where the item's own parts start, right of the lines and the button */
static int parts_left(HWND h, const struct tv *t, const struct node *n)
{
    return (depth(n) + at_root(h)) * t->indent - t->x;
}

static int text_left(HWND h, const struct tv *t, const struct node *n)
{
    return parts_left(h, t, n) + state_width(t, n) + image_width(t);
}

static int text_right(HWND h, struct tv *t, struct node *n)
{
    if (!n->width)
        measure(h, n);
    return text_left(h, t, n) + n->width;
}

static int row_height(HWND h, int v)
{
    return (style(h) & TVS_NONEVENHEIGHT) || v < 0 ? v : v & ~1;
}

static void metrics(HWND h, struct tv *t)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    TEXTMETRICA tm;
    int cx = 0, cy = 0;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    t->texth = tm.tmHeight;
    if (t->il)
        ImageList_GetIconSize(t->il, &cx, &cy);
    if (!t->own_rowh)
        t->rowh = row_height(h, imax(tm.tmHeight + 3, cy + 1));
}

/* a row's rectangle; FALSE when the item is in a closed branch */
static int row_rect(HWND h, struct tv *t, const struct node *n, RECT *r)
{
    int row = is_visible(n) ? row_of(t, n) : -1;
    if (row < 0)
        return FALSE;
    GetClientRect(h, r);
    r->left = 0;
    r->top = (row - t->top) * t->rowh;
    r->bottom = r->top + t->rowh;
    return TRUE;
}

static void redraw(HWND h, struct tv *t)
{
    if (!t->no_redraw)
        InvalidateRect(h, NULL, TRUE);
}

static void redraw_item(HWND h, struct tv *t, const struct node *n)
{
    RECT r;
    if (n && !t->no_redraw && row_rect(h, t, n, &r))
        InvalidateRect(h, &r, FALSE);
}

/* ------------------------------------------------------------- scrolling */

static void count_rows(HWND h, struct tv *t)
{
    if (!t->stale)
        return;
    t->stale = 0;
    t->rows = t->across = 0;
    for (struct node *n = t->root.child; n; ) {
        int right = text_right(h, t, n) + t->x;     /* can ask the program */
        if (!ALIVE())
            return;
        if (!N(n)) {
            t->stale = 1;
            return;
        }
        t->across = imax(t->across, right);
        t->rows++;
        n = next_visible(n);
    }
}

static int set_bar(HWND h, int bar, int need, int max, int pg, int pos)
{
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, max, (UINT)pg, pos, 0 };
    int was = (style(h) & (bar == SB_VERT ? WS_VSCROLL : WS_HSCROLL)) != 0;
    if (need)
        SetScrollInfo(h, bar, &si, TRUE);
    if (need != was)
        ShowScrollBar(h, bar, need);
    return need != was;
}

static void update_scroll(HWND h, struct tv *t)
{
    if (t->in_scroll || t->no_redraw)
        return;
    count_rows(h, t);
    if (!ALIVE())
        return;
    DWORD st = style(h);
    int was_top = t->top, was_x = t->x;
    t->in_scroll = 1;
    if (st & TVS_NOSCROLL) {
        t->top = t->x = 0;
        set_bar(h, SB_VERT, 0, 0, 0, 0);
        set_bar(h, SB_HORZ, 0, 0, 0, 0);
    } else {
        /* each bar takes room from the other direction */
        RECT c;
        int sx = GetSystemMetrics(SM_CXVSCROLL), sy = GetSystemMetrics(SM_CYHSCROLL), rh = imax(t->rowh, 1);
        GetClientRect(h, &c);
        int w = c.right + (st & WS_VSCROLL ? sx : 0), ht = c.bottom + (st & WS_HSCROLL ? sy : 0);
        int v = 0, z = 0;
        for (int k = 0; k < 2; k++) {
            v = t->rows > (ht - (z ? sy : 0)) / rh;
            z = !(st & TVS_NOHSCROLL) && t->across > w - (v ? sx : 0);
        }
        int pg = (ht - (z ? sy : 0)) / rh, pw = w - (v ? sx : 0);
        t->top = v ? imax(0, imin(t->top, t->rows - imax(pg, 1))) : 0;
        t->x = z ? imax(0, imin(t->x, t->across - pw)) : 0;
        set_bar(h, SB_VERT, v, t->rows - 1, pg, t->top);
        set_bar(h, SB_HORZ, z, t->across - 1, pw, t->x);
    }
    t->in_scroll = 0;
    if (t->top != was_top || t->x != was_x)
        redraw(h, t);
}

static int edit_end(HWND h, int cancel);

static int scroll_to(HWND h, struct tv *t, int top, int x)
{
    int ot = t->top, ox = t->x;
    t->top = imax(0, top);
    t->x = imax(0, x);
    update_scroll(h, t);
    if (ALIVE() && (t->top != ot || t->x != ox)) {
        redraw(h, t);
        return TRUE;
    }
    return FALSE;
}

static int expand(HWND h, struct tv *t, struct node *n, UINT code, int tell);

/* opens the item's parents, from the root down */
static int open_parents(HWND h, struct tv *t, struct node *n, int always)
{
    struct node *p = n->parent;
    if (!p || !p->parent)
        return 0;
    int opened = open_parents(h, t, p, always);
    if (ALIVE() && N(n) && !(p->state & TVIS_EXPANDED))
        opened |= expand(h, t, p, TVE_EXPAND, always);
    return opened;
}

/* the label's start, or all of it, comes into view across */
static void show_label(HWND h, struct tv *t, struct node *n)
{
    RECT c;
    int right = text_right(h, t, n);
    if (!ALIVE() || !N(n))
        return;
    int left = text_left(h, t, n);
    GetClientRect(h, &c);
    if (right > c.right)
        scroll_to(h, t, t->top, t->x + imin(left, right - c.right));
    else if (left < 0)
        scroll_to(h, t, t->top, t->x + left);
}

/* TRUE when the rows moved */
static int ensure_visible(HWND h, struct tv *t, struct node *n, int always)
{
    open_parents(h, t, n, always);
    if (!ALIVE() || !N(n) || !is_visible(n))
        return FALSE;
    int r = row_of(t, n), pg = imax(1, page(h, t));
    int moved = r < t->top ? scroll_to(h, t, r, t->x) : r >= t->top + pg ? scroll_to(h, t, r - pg + 1, t->x) : FALSE;
    if (ALIVE() && t->x)
        show_label(h, t, n);
    return moved;
}

/* --------------------------------------------------------- notifications */

static void tell_item(TVITEMA *it, const struct node *n, UINT mask)
{
    it->mask = mask;
    if (!n)
        return;
    it->hItem = (HTREEITEM)n;
    it->lParam = n->lp;
    if (mask & TVIF_STATE) {
        it->state = n->state;
        it->stateMask = ~0u;
    }
    if (mask & TVIF_IMAGE)
        it->iImage = n->image;
    if (mask & TVIF_SELECTEDIMAGE)
        it->iSelectedImage = n->selimage;
}

static LRESULT tell(HWND h, UINT code, UINT action, struct node *old, struct node *nw, UINT mask, POINT *at)
{
    NMTREEVIEWA n;
    memset(&n, 0, sizeof n);
    n.action = action;
    if (code == TVN_DELETEITEMA) {
        tell_item(&n.itemOld, old, mask);
    } else {
        if (code == TVN_SELCHANGINGA || code == TVN_SELCHANGEDA || code == TVN_SINGLEEXPAND)
            tell_item(&n.itemOld, old, mask);
        tell_item(&n.itemNew, nw, mask);
    }
    if (mask & TVIF_CHILDREN)
        n.itemNew.cChildren = 1;
    if (at)
        n.ptDrag = *at;
    return cc_notify(h, code, &n.hdr);
}

/* ------------------------------------------------- opening and selecting */

static int inside(const struct node *n, const struct node *branch)
{
    for (; n; n = n->parent)
        if (n == branch)
            return 1;
    return 0;
}

static int select_node(HWND h, struct tv *t, struct node *n, UINT cause);
static void delete_node(HWND h, struct tv *t, struct node *n);

/* tell: the parent hears of it every time, not only the first */
static int expand(HWND h, struct tv *t, struct node *n, UINT code, int always)
{
    int kids = node_kids(h, n);
    if (kids <= 0)
        return FALSE;
    int open = (n->state & TVIS_EXPANDED) != 0;
    UINT act = code & TVE_TOGGLE;
    UINT mask = TVIF_HANDLE | TVIF_IMAGE | TVIF_PARAM | TVIF_STATE | TVIF_SELECTEDIMAGE;
    if (n->kids != KIDS_AUTO)
        mask |= TVIF_CHILDREN;
    if (act == TVE_TOGGLE)
        act = open ? TVE_COLLAPSE : TVE_EXPAND;
    if (act == TVE_EXPAND) {
        int partial = (code & TVE_EXPANDPARTIAL) == TVE_EXPANDPARTIAL;
        int say = always || !(n->state & TVIS_EXPANDEDONCE);
        if (open && !always) {
            if (!partial)
                n->state &= ~TVIS_EXPANDPARTIAL;
            tv_event(h, t, EVENT_OBJECT_STATECHANGE, n);
            return TRUE;
        }
        if (say && (tell(h, TVN_ITEMEXPANDINGA, act, NULL, n, mask, NULL) || !ALIVE() || !N(n)))
            return FALSE;
        if (!n->child)
            return FALSE;
        n->state = (WORD)((n->state & ~TVIS_EXPANDPARTIAL) | TVIS_EXPANDED | (partial ? TVIS_EXPANDPARTIAL : 0));
        t->stale = 1;
        redraw(h, t);
        update_scroll(h, t);
        if (!ALIVE() || !N(n))
            return FALSE;
        if (is_visible(n)) {
            /* the children come into view, as far as the item stays in it */
            int r = row_of(t, n), end = row_of(t, last_row(n)), pg = imax(1, page(h, t));
            if (end >= t->top + pg)
                scroll_to(h, t, imin(r, end - pg + 1), t->x);
        }
        if (say && (tell(h, TVN_ITEMEXPANDEDA, act, NULL, n, mask, NULL), !ALIVE() || !N(n)))
            return FALSE;
        n->state |= TVIS_EXPANDEDONCE;
        tv_event(h, t, EVENT_OBJECT_STATECHANGE, n);
        return TRUE;
    }
    if (act != TVE_COLLAPSE)
        return FALSE;
    if (always && (tell(h, TVN_ITEMEXPANDINGA, act, NULL, n, mask, NULL) || !ALIVE() || !N(n)))
        return FALSE;
    if (!(n->state & TVIS_EXPANDED))
        return FALSE;
    n->state &= ~(TVIS_EXPANDED | TVIS_EXPANDPARTIAL);
    t->stale = 1;
    redraw(h, t);
    /* the selection inside moves up to the item */
    if (t->sel && t->sel != n && inside(t->sel, n)) {
        if (always) {
            select_node(h, t, n, TVC_UNKNOWN);
            if (!ALIVE() || !N(n))
                return FALSE;
        } else {
            t->sel->state &= ~TVIS_SELECTED;
            t->sel = n;
            n->state |= TVIS_SELECTED;
            if (!selected_event(h, t, n))
                return FALSE;
        }
    }
    if (code & TVE_COLLAPSERESET & ~TVE_TOGGLE) {
        if (!tv_event(h, t, EVENT_OBJECT_DESTROY, n))
            return FALSE;
        while (n->child) {
            delete_node(h, t, n->child);
            if (!ALIVE())
                return FALSE;
        }
        n->state &= ~TVIS_EXPANDEDONCE;
        n->kids = 1;            /* the program fills it again when it opens */
    }
    update_scroll(h, t);
    if (ALIVE() && always && N(n))
        tell(h, TVN_ITEMEXPANDEDA, act, NULL, n, mask, NULL);
    if (ALIVE() && N(n))
        tv_event(h, t, EVENT_OBJECT_STATECHANGE, n);
    return TRUE;
}

/* TVS_SINGLEEXPAND: the branch left closes, the new one opens */
static void single_expand(HWND h, struct tv *t, struct node *old, struct node *n)
{
    LRESULT keep = tell(h, TVN_SINGLEEXPAND, 0, old, n, TVIF_HANDLE | TVIF_PARAM, NULL);
    if (!ALIVE())
        return;
    for (struct node *p = N(old), *up; p && p->parent && N(n) && !(keep & TVNRET_SKIPOLD); p = N(up)) {
        up = p->parent->parent ? p->parent : NULL;
        if ((p->state & TVIS_EXPANDED) && !inside(n, p)) {
            expand(h, t, p, TVE_COLLAPSE, 1);
            if (!ALIVE())
                return;
        }
    }
    if (N(n) && !(keep & TVNRET_SKIPNEW) && !(n->state & TVIS_EXPANDED))
        expand(h, t, n, TVE_EXPAND, 1);
}

static int select_node(HWND h, struct tv *t, struct node *n, UINT cause)
{
    const UINT mask = TVIF_HANDLE | TVIF_PARAM | TVIF_STATE;
    if (n == t->sel)
        return TRUE;
    if (tell(h, TVN_SELCHANGINGA, cause, t->sel, n, mask, NULL) || !ALIVE())
        return FALSE;
    if (n && !N(n))
        return FALSE;
    struct node *old = t->sel;
    if (old) {
        old->state &= ~TVIS_SELECTED;
        redraw_item(h, t, old);
    }
    if (n)
        ensure_visible(h, t, n, 1);
    if (!ALIVE() || (n && !N(n)))
        return FALSE;
    old = t->sel;
    t->sel = n;
    if (n) {
        n->state |= TVIS_SELECTED;
        redraw_item(h, t, n);
    }
    tell(h, TVN_SELCHANGEDA, cause, old, n, mask, NULL);
    if (ALIVE() && (!n || N(n)))
        selected_event(h, t, n);
    if (ALIVE())
        UpdateWindow(h);
    if (ALIVE() && N(n) && t->sel == n && cause != TVC_BYKEYBOARD && (style(h) & TVS_SINGLEEXPAND))
        single_expand(h, t, old, n);
    return TRUE;
}

static int drop_on(HWND h, struct tv *t, struct node *n)
{
    if (t->drop != n) {
        if (t->drop) {
            t->drop->state &= ~TVIS_DROPHILITED;
            redraw_item(h, t, t->drop);
        }
        t->drop = n;
        if (n) {
            n->state |= TVIS_DROPHILITED;
            redraw_item(h, t, n);
        }
        redraw_item(h, t, t->sel);
    }
    return TRUE;
}

/* ------------------------------------------------------------------ items */

static void set_text(struct node *n, const char *s)
{
    char *was = n->text;
    n->text = !s || s == LPSTR_TEXTCALLBACKA ? CB_TEXT : cc_strdup(s);
    if (was && was != CB_TEXT)
        mem_free(was);
    n->width = 0;
}

static int compare(const char *a, const char *b)
{
    return CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, a, -1, b, -1) - CSTR_EQUAL;
}

static void set_node(struct node *n, const TVITEMA *it)
{
    if (it->mask & TVIF_TEXT)
        set_text(n, it->pszText);
    if (it->mask & TVIF_IMAGE)
        n->image = it->iImage;
    if (it->mask & TVIF_SELECTEDIMAGE)
        n->selimage = it->iSelectedImage;
    if (it->mask & TVIF_PARAM)
        n->lp = it->lParam;
    if (it->mask & TVIF_CHILDREN)
        n->kids = it->cChildren;
    if (it->mask & TVIF_STATE) {
        if ((it->stateMask & TVIS_BOLD) && ((n->state ^ it->state) & TVIS_BOLD))
            n->width = 0;
        n->state = (WORD)((n->state & ~it->stateMask) | (it->state & it->stateMask));
    }
}

static void unlink_node(struct node *n)
{
    if (n->prev)
        n->prev->next = n->next;
    else
        n->parent->child = n->next;
    if (n->next)
        n->next->prev = n->prev;
    else
        n->parent->last = n->prev;
    n->prev = n->next = NULL;
}

static void link_after(struct node *parent, struct node *after, struct node *n)
{
    n->parent = parent;
    n->prev = after;
    n->next = after ? after->next : parent->child;
    if (n->next)
        n->next->prev = n;
    else
        parent->last = n;
    if (after)
        after->next = n;
    else
        parent->child = n;
}

static struct node *insert(HWND h, struct tv *t, const TVINSERTSTRUCTA *is)
{
    struct node *parent = is_root_item(is->hParent) ? &t->root : N(is->hParent);
    struct node *n = parent ? mem_alloc(sizeof *n) : NULL;
    if (!n)
        return NULL;
    n->owner = t;
    n->kids = KIDS_AUTO;
    set_node(n, &is->item);
    if ((style(h) & TVS_CHECKBOXES) && !(n->state & TVIS_STATEIMAGEMASK))
        n->state |= INDEXTOSTATEIMAGEMASK(1);
    struct node *after = parent->last;
    if (is->hInsertAfter == TVI_FIRST) {
        after = NULL;
    } else if (is->hInsertAfter == TVI_SORT) {
        char a[MAXTEXT], b[MAXTEXT];
        const char *s = node_text(h, n, a, sizeof a);
        after = NULL;
        for (struct node *c = parent->child; c && s; c = c->next) {
            const char *o = node_text(h, c, b, sizeof b);
            if (!o || compare(o, s) > 0)
                break;
            after = c;
        }
        if (!ALIVE() || (parent != &t->root && !N(parent)))
            return NULL;
    } else {
        struct node *a = N(is->hInsertAfter);
        if (a && a->parent == parent)
            after = a;
    }
    link_after(parent, after, n);
    t->count++;
    if (is_visible(n)) {
        if (t->no_redraw || t->stale) {
            t->stale = 1;
        } else {
            t->across = imax(t->across, text_right(h, t, n) + t->x);
            t->rows++;
            if (!ALIVE() || !N(n))
                return NULL;
        }
        update_scroll(h, t);
        if (!ALIVE())
            return NULL;
        redraw(h, t);
    }
    if (!n->prev && !n->next && parent != &t->root)
        redraw_item(h, t, parent);      /* its button appears */
    return tv_event(h, t, EVENT_OBJECT_CREATE, n) ? n : NULL;
}

/* the item and all under it, the children first */
static void delete_node(HWND h, struct tv *t, struct node *n)
{
    if ((n == &t->root && !tv_event(h, t, EVENT_OBJECT_STATECHANGE, n)) || !tv_event(h, t, EVENT_OBJECT_DESTROY, n))
        return;
    while (n->child) {
        delete_node(h, t, n->child);
        if (!ALIVE())
            return;
    }
    if (n == &t->root)
        return;
    if (t->edited == n) {
        edit_end(h, TRUE);
        if (!ALIVE())
            return;
    }
    if (t->sel == n)
        t->sel = NULL;
    tell(h, TVN_DELETEITEMA, 0, n, NULL, TVIF_HANDLE | TVIF_PARAM, NULL);
    if (!ALIVE() || !N(n))
        return;
    t->stale = 1;
    unlink_node(n);
    if (t->drop == n)
        t->drop = NULL;
    if (t->mark == n)
        t->mark = NULL;
    if (t->tipped == n)
        t->tipped = NULL;
    n->owner = NULL;
    if (n->text && n->text != CB_TEXT)
        mem_free(n->text);
    mem_free(n);
    t->count--;
}

static int delete_item(HWND h, struct tv *t, struct node *n)
{
    struct node *to = NULL;
    int all = n == &t->root;
    if (!all && t->sel && inside(t->sel, n))        /* the selection goes to a neighbour */
        to = n->next ? n->next : n->prev ? n->prev : n->parent != &t->root ? n->parent : NULL;
    if (t->top && !all) {   /* the first item shown stays where it is */
        struct node *first = node_at_row(t, t->top);
        if (first && first != n && inside(first, n))
            t->top = imax(0, row_of(t, n));
    }
    delete_node(h, t, n);
    if (!ALIVE())
        return TRUE;
    if (all)
        t->top = t->x = 0;
    redraw(h, t);
    update_scroll(h, t);
    if (ALIVE() && N(to))
        select_node(h, t, to, TVC_UNKNOWN);
    return TRUE;
}

static struct node *get_next(struct tv *t, struct node *n, UINT code)
{
    switch (code) {
    case TVGN_ROOT: return t->root.child;
    case TVGN_CARET: return t->sel;
    case TVGN_DROPHILITE: return t->drop;
    case TVGN_FIRSTVISIBLE: return node_at_row(t, t->top);
    case TVGN_LASTVISIBLE: return t->root.last ? last_row(t->root.last) : NULL;
    }
    if (!n)
        return code == TVGN_CHILD ? t->root.child : NULL;
    switch (code) {
    case TVGN_NEXT: return n->next;
    case TVGN_PREVIOUS: return n->prev;
    case TVGN_PARENT: return n->parent == &t->root ? NULL : n->parent;
    case TVGN_CHILD: return n->child;
    case TVGN_NEXTVISIBLE: return next_visible(n);
    case TVGN_PREVIOUSVISIBLE: return prev_visible(n);
    }
    return NULL;
}

/* ---------------------------------------------------------------- sorting */

struct order {
    PFNTVCOMPARE cmp;
    LPARAM data;
};
static int in_order(HWND h, const struct order *o, struct node *a, struct node *b)
{
    if (o->cmp)
        return o->cmp(a->lp, b->lp, o->data) <= 0;
    char x[MAXTEXT], y[MAXTEXT];
    const char *s = node_text(h, a, x, sizeof x), *r = node_text(h, b, y, sizeof y);
    return !s || !r || compare(s, r) <= 0;
}

/* a merge sort of a list linked by next: equal items keep their order */
static struct node *sort_list(HWND h, const struct order *o, struct node *l, int n)
{
    if (n < 2) {
        if (l)
            l->next = NULL;
        return l;
    }
    struct node *m = l, *head = NULL, **end = &head;
    for (int i = 0; i < n / 2; i++)
        m = m->next;
    struct node *b = sort_list(h, o, m, n - n / 2), *a = l;
    a = sort_list(h, o, l, n / 2);
    while (a && b) {
        struct node **from = in_order(h, o, a, b) ? &a : &b;
        *end = *from;
        *from = (*from)->next;
        end = &(*end)->next;
    }
    *end = a ? a : b;
    return head;
}

/* one level only, whatever wParam says */
static int sort_children(HWND h, struct tv *t, struct node *p, const struct order *o)
{
    int n = 0;
    if (!p || !p->child)
        return FALSE;
    for (struct node *c = p->child; c; c = c->next)
        n++;
    p->child = sort_list(h, o, p->child, n);
    p->last = NULL;
    for (struct node *c = p->child; c; c = c->next) {
        c->prev = p->last;
        p->last = c;
    }
    redraw(h, t);
    tv_event(h, t, EVENT_OBJECT_REORDER, NULL);
    return TRUE;
}

/* ------------------------------------------------------------ hit testing */

static struct node *hit(HWND h, struct tv *t, int x, int y, UINT *flags)
{
    RECT c;
    GetClientRect(h, &c);
    *flags = (y < 0 ? TVHT_ABOVE : y > c.bottom ? TVHT_BELOW : 0) | (x < 0 ? TVHT_TOLEFT : x > c.right ? TVHT_TORIGHT : 0);
    if (*flags)
        return NULL;
    struct node *n = node_at_row(t, t->top + y / imax(t->rowh, 1));
    if (!n) {
        *flags = TVHT_NOWHERE;
        return NULL;
    }
    int left = parts_left(h, t, n), icon = left + state_width(t, n), text = icon + image_width(t);
    if (x < left) {
        int kids = (style(h) & TVS_HASBUTTONS) && x >= left - t->indent ? node_kids(h, n) : 0;
        if (kids < 0)
            return NULL;
        *flags = kids ? TVHT_ONITEMBUTTON : TVHT_ONITEMINDENT;
    } else if (x < icon) {
        *flags = TVHT_ONITEMSTATEICON;
    } else if (x < text) {
        *flags = TVHT_ONITEMICON;
    } else {
        int right = text_right(h, t, n);
        if (!ALIVE() || !N(n))
            return NULL;
        *flags = x <= right ? TVHT_ONITEMLABEL : TVHT_ONITEMRIGHT;
    }
    return n;
}

/* ------------------------------------------------------------- check boxes */

/* the state images of TVS_CHECKBOXES, of the size of the items' images: none,
 * an empty box, a checked box */
static HIMAGELIST check_images(int cx, int cy)
{
    static const BYTE mark[7] = { 0x01, 0x03, 0x47, 0x6E, 0x7C, 0x38, 0x10 };
    HIMAGELIST l = ImageList_Create(cx, cy, ILC_COLORDDB | ILC_MASK, 3, 1);
    HDC s = GetDC(NULL), dc = CreateCompatibleDC(s);
    HBITMAP b = CreateCompatibleBitmap(s, 3 * cx, cy);
    const COLORREF none = RGB(255, 0, 255);
    HBRUSH bg = CreateSolidBrush(none);
    ReleaseDC(NULL, s);
    HGDIOBJ o = SelectObject(dc, b);
    RECT r = { 0, 0, 3 * cx, cy };
    int side = imin(13, imin(cx, cy)), left = (cx + 1 - side) / 2, top = (cy + 1 - side) / 2, in = (side - 7) / 2;
    FillRect(dc, &r, bg);
    for (int k = 1; k < 3; k++) {
        RECT box = { k * cx + left, top, k * cx + left + side, top + side };
        FillRect(dc, &box, GetSysColorBrush(COLOR_WINDOW));
        FrameRect(dc, &box, GetSysColorBrush(COLOR_GRAYTEXT));
    }
    for (int y = 0; y < 7; y++)
        for (int x = 0; x < 7; x++)
            if (mark[y] & (0x40 >> x))
                SetPixel(dc, 2 * cx + left + in + x, top + in + y, GetSysColor(COLOR_WINDOWTEXT));
    SelectObject(dc, o);
    DeleteDC(dc);
    DeleteObject(bg);
    ImageList_AddMasked(l, b, none);
    DeleteObject(b);
    return l;
}

/* every item starts unchecked */
static void check_boxes(HWND h, struct tv *t)
{
    int cx = 16, cy = 16;
    if (t->il)
        ImageList_GetIconSize(t->il, &cx, &cy);
    t->checks = t->sil = check_images(cx, cy);
    for (struct node *n = t->root.child; n; ) {
        n->state = (WORD)((n->state & ~TVIS_STATEIMAGEMASK) | INDEXTOSTATEIMAGEMASK(1));
        if (n->child)
            n = n->child;
        else {
            while (n->parent && !n->next)
                n = n->parent;
            n = n->next;
        }
    }
    t->stale = 1;
    redraw(h, t);
}

static void toggle_check(HWND h, struct tv *t, struct node *n)
{
    UINT k = (n->state & TVIS_STATEIMAGEMASK) >> 12;
    n->state = (WORD)((n->state & ~TVIS_STATEIMAGEMASK) | INDEXTOSTATEIMAGEMASK(k == 1 ? 2 : 1));
    redraw_item(h, t, n);
    tv_event(h, t, EVENT_OBJECT_STATECHANGE, n);
}

/* ---------------------------------------------------------------- drawing */

static void dotted(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    if (x0 == x1)
        for (int y = (y0 + 1) & ~1; y < y1; y += 2)
            SetPixelV(dc, x0, y, c);
    else
        for (int x = x0; x < x1; x += 2)
            SetPixelV(dc, x, y0, c);
}

/* the lines and the button left of an item; mid: where in a level's cell
 * the lines are, under the middle of the parent's image */
static void draw_lines(HWND h, struct tv *t, HDC dc, struct node *n, const RECT *r, int kids)
{
    DWORD st = style(h);
    COLORREF line = t->line == CLR_DEFAULT ? GetSysColor(COLOR_GRAYTEXT) : t->line;
    int left = parts_left(h, t, n), root = at_root(h);
    int mid = (t->il ? image_width(t) - 3 : t->indent) / 2;
    int x = left - t->indent + mid, my = r->top + t->rowh / 2;
    int up = n->prev || n->parent != &t->root;
    if (!depth(n) && !root)
        return;
    if (my & 1)                         /* the dots are on even lines */
        my += (st & TVS_HASLINES) && !up ? -1 : 1;
    if (st & TVS_HASLINES) {
        dotted(dc, x, my, left, my, line);
        if (up)
            dotted(dc, x, r->top, x, my, line);
        if (n->next)
            dotted(dc, x, my, x, r->bottom, line);
        int px = x - t->indent;
        for (struct node *p = n->parent; p->parent && (p->parent->parent || root); p = p->parent, px -= t->indent)
            if (p->next)
                dotted(dc, px, r->top, px, r->bottom, line);
    }
    if ((st & TVS_HASBUTTONS) && kids > 0) {
        RECT b = { x - 4, my - 4, x + 5, my + 5 }, m = { x - 2, my, x + 3, my + 1 };
        HBRUSH frame = CreateSolidBrush(line), sign = CreateSolidBrush(t->fg == CLR_NONE ? GetSysColor(COLOR_WINDOWTEXT) : t->fg);
        HBRUSH bk = CreateSolidBrush(t->bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : t->bk);
        FillRect(dc, &b, bk);
        FrameRect(dc, &b, frame);
        FillRect(dc, &m, sign);
        if (!(n->state & TVIS_EXPANDED) || (n->state & TVIS_EXPANDPARTIAL)) {
            RECT v = { x, my - 2, x + 1, my + 3 };
            FillRect(dc, &v, sign);
        }
        DeleteObject(bk);
        DeleteObject(sign);
        DeleteObject(frame);
    }
}

static void draw_mark(HWND h, struct tv *t, HDC dc)
{
    RECT r;
    if (!t->mark || !row_rect(h, t, t->mark, &r))
        return;
    HBRUSH b = CreateSolidBrush(t->mark_color == CLR_DEFAULT ? GetSysColor(COLOR_WINDOWTEXT) : t->mark_color);
    int y = t->mark_after ? r.bottom : r.top, x = text_left(h, t, t->mark);
    RECT l = { x, y - 1, r.right - 1, y + 1 }, a = { x, y - 3, x + 2, y + 3 }, z = { r.right - 3, y - 3, r.right - 1, y + 3 };
    FillRect(dc, &l, b);
    FillRect(dc, &a, b);
    FillRect(dc, &z, b);
    DeleteObject(b);
}

/* one row; returns FALSE when drawing must stop: the item or the window went */
static int draw_item(HWND h, struct tv *t, HDC dc, struct node *n, const RECT *r, LRESULT told)
{
    DWORD st = style(h);
    int focus = GetFocus() == h;
    COLORREF bk = t->bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : t->bk;
    COLORREF fg = t->fg == CLR_NONE ? GetSysColor(COLOR_WINDOWTEXT) : t->fg, tbk = bk;
    int chosen = (n->state & TVIS_SELECTED) != 0, drop = (n->state & TVIS_DROPHILITED) != 0;
    if (drop || (chosen && focus && !t->drop)) {
        fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
        tbk = GetSysColor(COLOR_HIGHLIGHT);
    } else if (chosen && !focus && !t->drop && (st & TVS_SHOWSELALWAYS)) {
        fg = GetSysColor(COLOR_BTNTEXT);
        tbk = GetSysColor(COLOR_BTNFACE);
    }
    /* what the parent keeps, asked for in one message */
    UINT want = (n->text == CB_TEXT ? TVIF_TEXT : 0) | (n->kids == I_CHILDRENCALLBACK ? TVIF_CHILDREN : 0);
    int image = chosen ? n->selimage : n->image;
    if (t->il && image == I_IMAGECALLBACK)
        want |= chosen ? TVIF_SELECTEDIMAGE : TVIF_IMAGE;
    char buf[MAXTEXT];
    int kids = n->kids == KIDS_AUTO ? n->child != NULL : n->kids != 0;
    const char *s = n->text == CB_TEXT ? buf : n->text ? n->text : "";
    if (want) {
        TVITEMA it;
        if (!ask(h, n, want, buf, sizeof buf, &it))
            return FALSE;
        if (want & TVIF_CHILDREN)
            kids = it.cChildren != 0;
        if (want & (TVIF_SELECTEDIMAGE | TVIF_IMAGE))
            image = chosen ? it.iSelectedImage : it.iImage;
    }
    HGDIOBJ of = SelectObject(dc, node_font(t, n));
    COLORREF ofg = SetTextColor(dc, fg), obk = SetBkColor(dc, tbk);
    NMTVCUSTOMDRAW cd;
    LRESULT a = 0;
    int ok = TRUE;
    if (told & CDRF_NOTIFYITEMDRAW) {
        memset(&cd, 0, sizeof cd);
        cd.nmcd.dwDrawStage = CDDS_ITEMPREPAINT;
        cd.nmcd.hdc = dc;
        cd.nmcd.rc = *r;
        cd.nmcd.dwItemSpec = (DWORD_PTR)n;
        cd.nmcd.uItemState = (chosen ? CDIS_SELECTED : 0) | (chosen && focus ? CDIS_FOCUS : 0);
        cd.nmcd.lItemlParam = n->lp;
        cd.clrText = fg;
        cd.clrTextBk = tbk;
        cd.iLevel = depth(n);
        a = cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
        ok = ALIVE() && N(n);
        fg = cd.clrText;
        tbk = cd.clrTextBk;
    }
    if (ok && !(a & CDRF_SKIPDEFAULT)) {
        set_width(dc, n, s);
        draw_lines(h, t, dc, n, r, kids);
        int x = parts_left(h, t, n), sw = state_width(t, n), iw = image_width(t);
        RECT l = { x + sw + iw, r->top, x + sw + iw + n->width, r->bottom };
        int bar = (st & TVS_FULLROWSELECT) && !(st & TVS_HASLINES);
        if (bar) {                      /* the colour goes under the images and on to the edge */
            HBRUSH b = CreateSolidBrush(tbk);
            l.left = x;
            l.right = imax(l.right, r->right);
            FillRect(dc, &l, b);
            DeleteObject(b);
            l.left += sw + iw;
        }
        if (sw) {                       /* at the bottom of the row */
            int cx, cy;
            ImageList_GetIconSize(t->sil, &cx, &cy);
            ImageList_Draw(t->sil, (int)((n->state & TVIS_STATEIMAGEMASK) >> 12), dc, x, r->top + imax(0, t->rowh - cy), ILD_NORMAL);
        }
        if (iw && image >= 0) {
            int cx, cy;
            ImageList_GetIconSize(t->il, &cx, &cy);
            UINT how = n->state & TVIS_OVERLAYMASK;
            if (n->state & TVIS_CUT)
                how |= ILD_BLEND50;
            ImageList_DrawEx(t->il, image, dc, x + sw, r->top + imax(0, (t->rowh - cy) / 2), 0, 0, CLR_NONE,
                             n->state & TVIS_CUT ? bk : CLR_DEFAULT, how);
        }
        SetTextColor(dc, fg);
        SetBkColor(dc, tbk);
        if (t->edited != n)
            ExtTextOutA(dc, x + sw + iw + 2, r->top + (t->rowh - t->texth) / 2, ETO_OPAQUE | ETO_CLIPPED, &l, s, strlen(s), NULL);
        if (chosen && focus && !bar)    /* in the text's colours, as on Windows 98 */
            DrawFocusRect(dc, &l);
    }
    SetTextColor(dc, ofg);
    SetBkColor(dc, obk);
    SelectObject(dc, of);
    if (ok && (a & CDRF_NOTIFYPOSTPAINT) && !(a & CDRF_SKIPDEFAULT)) {
        cd.nmcd.dwDrawStage = CDDS_ITEMPOSTPAINT;
        cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
        ok = ALIVE() && N(n);
    }
    return ok;
}

static void paint(HWND h, struct tv *t, HDC given)
{
    PAINTSTRUCT ps;
    RECT c;
    if ((style(h) & TVS_CHECKBOXES) && !t->sil)
        check_boxes(h, t);
    HDC dc = given ? given : BeginPaint(h, &ps);
    GetClientRect(h, &c);
    RECT part = given ? c : ps.rcPaint;
    HBRUSH bk = CreateSolidBrush(t->bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : t->bk);
    NMTVCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.dwDrawStage = CDDS_PREPAINT;
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = c;
    cd.clrText = t->fg == CLR_NONE ? GetSysColor(COLOR_WINDOWTEXT) : t->fg;
    cd.clrTextBk = t->bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : t->bk;
    FillRect(dc, &part, bk);
    DeleteObject(bk);
    LRESULT told = cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
    int ok = ALIVE();
    if (ok && !(told & CDRF_SKIPDEFAULT)) {
        RECT r = c;
        r.top = 0;
        for (struct node *n = node_at_row(t, t->top); n && ok && r.top < part.bottom; ) {
            r.bottom = r.top + imax(t->rowh, 1);
            if (r.bottom > part.top)
                ok = draw_item(h, t, dc, n, &r, told);
            r.top = r.bottom;
            if (ok)
                n = next_visible(n);
        }
        if (ok)
            draw_mark(h, t, dc);
    }
    if (ok && (told & CDRF_NOTIFYPOSTPAINT)) {
        cd.nmcd.dwDrawStage = CDDS_POSTPAINT;
        cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
    }
    if (!given)
        EndPaint(h, &ps);
}

/* TVM_CREATEDRAGIMAGE: the item's image and label */
static HIMAGELIST drag_image(HWND h, struct tv *t, struct node *n)
{
    char buf[MAXTEXT];
    int iw = image_width(t), cx, cy;
    const char *s = iw && n ? node_text(h, n, buf, sizeof buf) : NULL;
    if (!s)
        return NULL;
    if (!n->width)
        measure(h, n);
    COLORREF bk = t->bk == CLR_NONE ? GetSysColor(COLOR_WINDOW) : t->bk;
    RECT r = { 0, 0, iw + n->width, t->rowh };
    HDC w = GetDC(h), dc = CreateCompatibleDC(w);
    HBITMAP b = CreateCompatibleBitmap(w, r.right, r.bottom);
    ReleaseDC(h, w);
    HBRUSH br = CreateSolidBrush(bk);
    HGDIOBJ o = SelectObject(dc, b), of = SelectObject(dc, node_font(t, n));
    FillRect(dc, &r, br);
    DeleteObject(br);
    ImageList_GetIconSize(t->il, &cx, &cy);
    if (n->image >= 0)
        ImageList_Draw(t->il, n->image, dc, 0, imax(0, (t->rowh - cy) / 2), ILD_NORMAL);
    SetTextColor(dc, t->fg == CLR_NONE ? GetSysColor(COLOR_WINDOWTEXT) : t->fg);
    SetBkColor(dc, bk);
    TextOutA(dc, iw + 2, (t->rowh - t->texth) / 2, s, (int)strlen(s));
    SelectObject(dc, of);
    SelectObject(dc, o);
    DeleteDC(dc);
    HIMAGELIST l = ImageList_Create(r.right, r.bottom, ILC_COLORDDB | ILC_MASK, 1, 1);
    if (l)
        ImageList_AddMasked(l, b, bk);
    DeleteObject(b);
    return l;
}

/* --------------------------------------------------------- label editing */

/* The box: the label's text, 14 pixels wider, over the middle of the row, with
 * its text over the label's. A large font leaves no room for a border. */
static void edit_place(HWND h, struct tv *t)
{
    RECT r, in;
    char s[MAXTEXT];
    if (!row_rect(h, t, t->edited, &r)) {
        SetWindowPos(t->edit, NULL, -2, IsWindowVisible(t->edit) ? 0 : -2, 4, IsWindowVisible(t->edit) ? 0 : 4,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    GetWindowTextA(t->edit, s, sizeof s);
    HDC dc = GetDC(t->edit);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    SIZE z = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &z);
    SelectObject(dc, o);
    ReleaseDC(t->edit, dc);
    SendMessageA(t->edit, EM_GETRECT, 0, (LPARAM)&in);
    int margin = imax(0, in.left - 2);
    int high = t->texth + (t->texth > 16 ? 0 : 4), x = text_left(h, t, t->edited) - margin;
    int over = high - t->rowh, y = r.top - (over > 0 ? imax(over / 2, 1) : over / 2), right = x + imax(z.cx + 14, 32) + 2 * margin;
    x = imax(x, 0);
    SetWindowPos(t->edit, NULL, x, y, right - x, high, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT WINAPI edit_proc(HWND e, UINT m, WPARAM wp, LPARAM lp)
{
    HWND h = GetParent(e);
    struct tv *t = DATA(h);
    WNDPROC old = t->edit_proc;
    switch (m) {
    case WM_GETDLGCODE:
        return CallWindowProcA(old, e, m, wp, lp) | DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (wp == VK_RETURN || wp == VK_ESCAPE) {
            edit_end(h, wp == VK_ESCAPE);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wp == VK_RETURN || wp == VK_ESCAPE)
            return 0;
        break;
    case WM_NCDESTROY:
        SetWindowLongA(e, GWL_WNDPROC, (LONG)old);
        break;
    }
    return CallWindowProcA(old, e, m, wp, lp);
}

/* Closes the label's edit box and tells the parent; the text becomes the
 * item's when it agrees. */
static int edit_end(HWND h, int cancel)
{
    struct tv *t = DATA(h);
    char s[MAXTEXT];
    if (!t->edit || t->ending)
        return FALSE;
    struct node *n = t->edited;
    HWND e = t->edit;
    NMTVDISPINFOA d;
    memset(&d, 0, sizeof d);
    t->ending = 1;
    if (!cancel) {
        GetWindowTextA(e, s, sizeof s);
        d.item.mask = TVIF_TEXT;
        d.item.pszText = s;
        d.item.cchTextMax = sizeof s;
    }
    d.item.hItem = (HTREEITEM)n;
    d.item.lParam = n->lp;
    if (GetFocus() == e)
        SetFocus(h);
    if (!ALIVE())
        return TRUE;
    ShowWindow(e, SW_HIDE);
    LRESULT keep = cc_notify(h, TVN_ENDLABELEDITA, &d.hdr);
    if (!ALIVE())
        return TRUE;
    t->edit = NULL;
    t->edited = NULL;
    t->ending = 0;
    DestroyWindow(e);
    if (N(n)) {
        if (keep && !cancel && d.item.pszText) {
            set_text(n, d.item.pszText);
            measure(h, n);
        }
        redraw_item(h, t, n);
    }
    return TRUE;
}

static HWND edit_begin(HWND h, struct tv *t, struct node *n)
{
    char buf[MAXTEXT];
    if (!(style(h) & TVS_EDITLABELS))
        return NULL;
    edit_end(h, FALSE);
    if (!ALIVE() || !N(n))
        return NULL;
    if (GetFocus() != h) {
        SetFocus(h);
        if (!ALIVE() || !N(n))
            return NULL;
    }
    const char *s = node_text(h, n, buf, sizeof buf);
    if (!s)
        return NULL;
    if (s != buf) {
        strncpy_(buf, s, sizeof buf);
        buf[sizeof buf - 1] = 0;
    }
    HWND e = CreateWindowExA(0, "EDIT", buf, WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0, 0, h, NULL, cc_inst, NULL);
    if (!e)
        return NULL;
    t->edit = e;
    t->edited = n;
    SendMessageA(e, EM_LIMITTEXT, sizeof buf, 0);
    SendMessageA(e, WM_SETFONT, (WPARAM)(t->font ? t->font : cc_font()), FALSE);
    t->edit_proc = (WNDPROC)SetWindowLongA(e, GWL_WNDPROC, (LONG)edit_proc);
    NMTVDISPINFOA d;
    memset(&d, 0, sizeof d);
    tell_item(&d.item, n, TVIF_HANDLE | TVIF_STATE | TVIF_PARAM | TVIF_TEXT);
    d.item.pszText = buf;
    d.item.cchTextMax = sizeof buf;
    LRESULT no = cc_notify(h, TVN_BEGINLABELEDITA, &d.hdr);
    if (!ALIVE())
        return NULL;
    if (no || !N(n) || t->edit != e) {
        if (t->edit == e) {
            t->edit = NULL;
            t->edited = NULL;
            DestroyWindow(e);
        }
        return NULL;
    }
    edit_place(h, t);
    SendMessageA(e, EM_SETSEL, 0, -1);
    SetFocus(e);                        /* before it is shown, as on Windows 98 SE */
    if (ALIVE() && t->edit == e)
        ShowWindow(e, SW_SHOWNOACTIVATE);
    return ALIVE() ? t->edit : NULL;
}

/* ---------------------------------------------------------------- tooltip */

static void make_tip(HWND h, struct tv *t)
{
    TOOLINFOA ti;
    t->tip = CreateWindowExA(WS_EX_TOOLWINDOW, TOOLTIPS_CLASSA, NULL, TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
                                         CW_USEDEFAULT, CW_USEDEFAULT, h, NULL, cc_inst, NULL);
    memset(&ti, 0, sizeof ti);
    ti.cbSize = sizeof ti;
    ti.uFlags = TTF_IDISHWND | TTF_TRANSPARENT;
    ti.hwnd = h;
    ti.uId = (UINT_PTR)h;
    ti.lpszText = LPSTR_TEXTCALLBACKA;
    SendMessageA(t->tip, TTM_ADDTOOLA, 0, (LPARAM)&ti);
}

/* the one TVM_SETTOOLTIPS gave goes with the tree too */
static void end_tip(struct tv *t)
{
    HWND w = t->tip;
    t->tip = NULL;
    if (w)
        DestroyWindow(w);
}

static struct node *under_mouse(HWND h, struct tv *t)
{
    POINT p;
    UINT f;
    GetCursorPos(&p);
    ScreenToClient(h, &p);
    struct node *n = hit(h, t, p.x, p.y, &f);
    return f & TVHT_ONITEM ? n : NULL;
}

/* A label that does not fit is shown whole over itself; with TVS_INFOTIP
 * the parent has something to say of the item. */
static LRESULT tip_notify(HWND h, struct tv *t, NMHDR *nm)
{
    struct node *n = t->tipped;
    RECT c, r;
    if (!n || !row_rect(h, t, n, &r))
        return 0;
    GetClientRect(h, &c);
    int left = text_left(h, t, n), cut = left < 0 || left + n->width > c.right;
    if (nm->code == TTN_NEEDTEXTA) {
        static char text[1024];
        text[0] = 0;
        if (style(h) & TVS_INFOTIP) {
            NMTVGETINFOTIPA i;
            memset(&i, 0, sizeof i);
            i.pszText = text;
            i.cchTextMax = sizeof text;
            i.hItem = (HTREEITEM)n;
            i.lParam = n->lp;
            cc_notify(h, TVN_GETINFOTIPA, &i.hdr);
            if (!ALIVE() || !N(n))
                return 0;
            if (i.pszText && i.pszText != text)
                strncpy_(text, i.pszText, sizeof text);
        }
        if (!text[0] && cut) {
            const char *s = node_text(h, n, text, MAXTEXT);
            if (s && s != text)
                strncpy_(text, s, sizeof text);
        }
        text[sizeof text - 1] = 0;
        ((NMTTDISPINFOA *)nm)->lpszText = text;
    } else if (nm->code == TTN_SHOW && cut && !(style(h) & TVS_INFOTIP)) {
        POINT p = { left - 1, r.top };
        ClientToScreen(h, &p);
        SetWindowPos(t->tip, NULL, p.x, p.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return TRUE;
    }
    return 0;
}

static void relay(HWND h, struct tv *t, UINT m, WPARAM wp, LPARAM lp)
{
    if (!t->tip)
        return;
    MSG msg = { h, m, wp, lp, (DWORD)GetMessageTime(), { 0, 0 } };
    if (m == WM_MOUSEMOVE) {
        struct node *n = under_mouse(h, t);
        if (!ALIVE())
            return;
        if (n != t->tipped) {           /* another item: the old text goes */
            SendMessageA(t->tip, TTM_POP, 0, 0);
            t->tipped = n;
        }
    }
    SendMessageA(t->tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
}

/* ------------------------------------------------------- mouse, keyboard */

/* The button is down on an item: waits until it is up (0) or the mouse has
 * moved far enough to drag the item (1). */
static int drags(HWND h, int right, int x, int y)
{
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
        if (!IsWindow(h) || GetCapture() != h)
            return 0;
    }
    ReleaseCapture();
    return 0;
}

static void click(HWND h, struct tv *t, int x, int y, int dbl, int right)
{
    UINT f;
    KillTimer(h, EDIT_TIMER);
    edit_end(h, FALSE);
    if (!ALIVE())
        return;
    int had_focus = GetFocus() == h;
    struct node *n = hit(h, t, x, y, &f);
    if (!ALIVE())
        return;
    if (!dbl) {
        struct node *drop = t->drop;
        int item = n && (f & (TVHT_ONITEMICON | TVHT_ONITEMLABEL)), dragged;
        if (right && item)
            drop_on(h, t, n);
        dragged = drags(h, right, x, y) && item && !(style(h) & TVS_DISABLEDRAGDROP);
        if (!ALIVE())
            return;
        if (dragged && N(n)) {
            POINT at = { x, y };
            tell(h, right ? TVN_BEGINRDRAGA : TVN_BEGINDRAGA, 0, NULL, n, TVIF_HANDLE | TVIF_PARAM | TVIF_STATE, &at);
        }
        if (ALIVE() && right && item)
            drop_on(h, t, N(drop));
        if (!ALIVE() || dragged)
            return;
    }
    LRESULT no = cc_notify(h, right ? (dbl ? NM_RDBLCLK : NM_RCLICK) : dbl ? NM_DBLCLK : NM_CLICK, NULL);
    if (!ALIVE())
        return;
    if (right) {
        if (!no) {
            POINT p = { x, y };
            ClientToScreen(h, &p);
            SendMessageA(cc_parent(h), WM_CONTEXTMENU, (WPARAM)h, MAKELPARAM(p.x, p.y));
        }
    } else if (!no && N(n)) {
        int row = (style(h) & TVS_FULLROWSELECT) && !(style(h) & TVS_HASLINES) && (f & (TVHT_ONITEMRIGHT | TVHT_ONITEMINDENT));
        if (f & TVHT_ONITEMBUTTON) {
            expand(h, t, n, TVE_TOGGLE, 1);
        } else if (f & TVHT_ONITEMSTATEICON) {
            if (style(h) & TVS_CHECKBOXES)
                toggle_check(h, t, n);
        } else if ((f & (TVHT_ONITEMICON | TVHT_ONITEMLABEL)) || row) {
            if (dbl)
                expand(h, t, n, TVE_TOGGLE, 1);
            else if (n != t->sel)
                select_node(h, t, n, TVC_BYMOUSE);
            else if (style(h) & TVS_SINGLEEXPAND)
                expand(h, t, n, TVE_TOGGLE, 1);
            else if (had_focus && (f & TVHT_ONITEMLABEL) && (style(h) & TVS_EDITLABELS))
                SetTimer(h, EDIT_TIMER, GetDoubleClickTime(), NULL);
        }
    }
    if (ALIVE() && GetFocus() != h)
        SetFocus(h);
}

/* VK_MULTIPLY: the item and all below it */
static void expand_all(HWND h, struct tv *t, struct node *n)
{
    expand(h, t, n, TVE_EXPAND, 1);
    if (!ALIVE() || !N(n))
        return;
    for (struct node *c = n->child; c && ALIVE() && N(c); c = c->next)
        if (c->child || c->kids != KIDS_AUTO)
            expand_all(h, t, c);
}

static void key(HWND h, struct tv *t, WPARAM vk)
{
    NMTVKEYDOWN k;
    memset(&k, 0, sizeof k);
    k.wVKey = (WORD)vk;
    KillTimer(h, EDIT_TIMER);
    if (cc_notify(h, TVN_KEYDOWN, &k.hdr) || !ALIVE())
        return;
    int pg = imax(1, page(h, t));
    if (GetKeyState(VK_CONTROL) < 0) {      /* scrolls, the selection stays */
        switch (vk) {
        case VK_UP: scroll_to(h, t, t->top - 1, t->x); break;
        case VK_DOWN: scroll_to(h, t, t->top + 1, t->x); break;
        case VK_PRIOR: scroll_to(h, t, t->top - pg, t->x); break;
        case VK_NEXT: scroll_to(h, t, t->top + pg, t->x); break;
        case VK_HOME: scroll_to(h, t, 0, t->x); break;
        case VK_END: scroll_to(h, t, t->rows, t->x); break;
        case VK_LEFT: SendMessageA(h, WM_HSCROLL, SB_LINELEFT, 0); break;
        case VK_RIGHT: SendMessageA(h, WM_HSCROLL, SB_LINERIGHT, 0); break;
        }
        return;
    }
    if (vk == VK_RETURN) {
        cc_notify(h, NM_RETURN, NULL);
        return;
    }
    struct node *s = t->sel, *to = NULL;
    if (!s)
        return;
    switch (vk) {
    case VK_UP: to = prev_visible(s); break;
    case VK_DOWN: to = next_visible(s); break;
    case VK_HOME: to = t->root.child; break;
    case VK_END: to = get_next(t, NULL, TVGN_LASTVISIBLE); break;
    case VK_PRIOR: case VK_NEXT: {
        int r = row_of(t, s) + (vk == VK_NEXT ? pg - 1 : 1 - pg);
        count_rows(h, t);
        if (ALIVE())
            to = node_at_row(t, imax(0, imin(r, t->rows - 1)));
        break;
    }
    case VK_LEFT:
        if ((s->state & TVIS_EXPANDED) && s->child)
            expand(h, t, s, TVE_COLLAPSE, 1);
        else if (s->parent != &t->root)
            to = s->parent;
        break;
    case VK_RIGHT:
        if (s->state & TVIS_EXPANDED)
            to = s->child;
        else
            expand(h, t, s, TVE_EXPAND, 1);
        break;
    case VK_BACK:
        if (s->parent != &t->root)
            to = s->parent;
        break;
    case VK_ADD: expand(h, t, s, TVE_EXPAND, 1); break;
    case VK_SUBTRACT: expand(h, t, s, TVE_COLLAPSE, 1); break;
    case VK_MULTIPLY: expand_all(h, t, s); break;
    case VK_SPACE:
        if (style(h) & TVS_CHECKBOXES)
            toggle_check(h, t, s);
        break;
    }
    if (to && ALIVE())
        select_node(h, t, to, TVC_BYKEYBOARD);
}

/* The next row after (or, with this, from) the selection whose text starts
 * with what was typed. */
static struct node *find_typed(HWND h, struct tv *t, int len, int from_this)
{
    struct node *n = from_this ? t->sel : next_visible(t->sel);
    char buf[MAXTEXT];
    if (!n)
        n = t->root.child;
    struct node *start = n;
    do {
        const char *s = node_text(h, n, buf, sizeof buf);
        if (!s)
            return NULL;
        if (CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, s, imin(len, (int)strlen(s)), t->typed, len) == CSTR_EQUAL)
            return n;
        n = next_visible(n);
        if (!n)
            n = t->root.child;
    } while (n != start);
    return NULL;
}

static void type(HWND h, struct tv *t, char c)
{
    DWORD now = (DWORD)GetMessageTime();
    if (t->ntyped && now - t->typed_at > GetDoubleClickTime() * 4)
        t->ntyped = 0;
    t->typed_at = now;
    if (!t->sel || (BYTE)c < ' ' || (c == ' ' && !t->ntyped) || t->ntyped >= MAXTEXT - 1)
        return;
    t->typed[t->ntyped++] = c;
    t->typed[t->ntyped] = 0;
    int same = 1;
    for (int i = 1; i < t->ntyped; i++)
        same &= t->typed[i] == t->typed[0];
    struct node *n = find_typed(h, t, t->ntyped, t->ntyped > 1);
    if (ALIVE() && same && t->ntyped > 1) {
        /* one letter again and again goes through the items it starts */
        if (!n)
            t->typed[t->ntyped = 1] = 0;
        n = find_typed(h, t, 1, 0);
    }
    if (!ALIVE())
        return;
    if (n)
        select_node(h, t, n, TVC_BYKEYBOARD);
}

/* --------------------------------------------------------------- messages */

static void change_style(HWND h, struct tv *t, DWORD old, DWORD now)
{
    if ((now & ~old) & TVS_CHECKBOXES)
        check_boxes(h, t);
    if ((old ^ now) & TVS_NOTOOLTIPS) {
        if (now & TVS_NOTOOLTIPS)
            end_tip(t);
        else
            make_tip(h, t);
    }
    if ((old ^ now) & TVS_NONEVENHEIGHT)
        metrics(h, t);
    t->stale = 1;
    update_scroll(h, t);
    redraw(h, t);
}

static int get_item(HWND h, TVITEMA *it)
{
    struct node *n = it ? item(it->hItem) : NULL;       /* of another tree too */
    if (!n)
        return FALSE;
    UINT want = 0;
    TVITEMA got;
    if ((it->mask & TVIF_TEXT) && n->text == CB_TEXT)
        want |= TVIF_TEXT;
    if ((it->mask & TVIF_IMAGE) && n->image == I_IMAGECALLBACK)
        want |= TVIF_IMAGE;
    if ((it->mask & TVIF_SELECTEDIMAGE) && n->selimage == I_IMAGECALLBACK)
        want |= TVIF_SELECTEDIMAGE;
    if ((it->mask & TVIF_CHILDREN) && n->kids == I_CHILDRENCALLBACK)
        want |= TVIF_CHILDREN;
    if (want && !ask(h, n, want, it->pszText, it->pszText ? it->cchTextMax : 0, &got))
        return FALSE;
    if ((it->mask & TVIF_TEXT) && !(want & TVIF_TEXT) && it->pszText && it->cchTextMax > 0) {
        strncpy_(it->pszText, n->text ? n->text : "", (unsigned)it->cchTextMax);
        it->pszText[it->cchTextMax - 1] = 0;
    }
    if (it->mask & TVIF_IMAGE)
        it->iImage = want & TVIF_IMAGE ? got.iImage : n->image;
    if (it->mask & TVIF_SELECTEDIMAGE)
        it->iSelectedImage = want & TVIF_SELECTEDIMAGE ? got.iSelectedImage : n->selimage;
    if (it->mask & TVIF_CHILDREN)
        it->cChildren = want & TVIF_CHILDREN ? got.cChildren : n->kids == KIDS_AUTO ? n->child != NULL : n->kids != 0;
    it->lParam = n->lp;         /* these two whatever the mask is */
    it->state = n->state;
    return TRUE;
}

static int set_item(HWND h, struct tv *t, const TVITEMA *it)
{
    struct node *n = it ? N(it->hItem) : NULL;
    if (!n)
        return FALSE;
    WORD was = n->state;
    set_node(n, it);
    WORD now = n->state;
    if (!n->width && is_visible(n))
        measure(h, n);
    if (!ALIVE() || !N(n))
        return TRUE;
    if ((was ^ n->state) & TVIS_EXPANDED) {
        t->stale = 1;
        update_scroll(h, t);
        redraw(h, t);
    }
    redraw_item(h, t, n);
    if ((it->mask & TVIF_TEXT) && !tv_event(h, t, EVENT_OBJECT_NAMECHANGE, n))
        return TRUE;
    if (((was ^ now) & TVIS_SELECTED) &&
        !(tv_event(h, t, EVENT_OBJECT_FOCUS, n) && tv_event(h, t, now & TVIS_SELECTED ? EVENT_OBJECT_SELECTIONADD : EVENT_OBJECT_SELECTIONREMOVE, n)))
        return TRUE;
    if ((was ^ now) & TVIS_STATEIMAGEMASK)
        tv_event(h, t, EVENT_OBJECT_STATECHANGE, n);
    return TRUE;
}

/* The Unicode forms: Windows 98 has them; the text goes through the ANSI ones. */
static LRESULT wide_item(HWND h, UINT m, TVITEMA *it, WPARAM wp, LPARAM lp)
{
    char a[MAXTEXT];
    LPSTR was = it->pszText;
    if (!(it->mask & TVIF_TEXT) || !was || was == (LPSTR)LPSTR_TEXTCALLBACKW)
        return treeview_proc(h, m, wp, lp);
    int n = it->cchTextMax, get = m == TVM_GETITEMA;
    a[0] = 0;
    if (!get) {
        WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)was, -1, a, sizeof a - 1, NULL, NULL);
        a[sizeof a - 1] = 0;
    }
    it->pszText = a;
    it->cchTextMax = get ? imin(n, sizeof a) : (int)sizeof a;
    LRESULT r = treeview_proc(h, m, wp, lp);
    it->pszText = was;
    it->cchTextMax = n;
    if (r && get && n > 0 && !MultiByteToWideChar(CP_ACP, 0, a, -1, (LPWSTR)was, n))
        ((LPWSTR)was)[n - 1] = 0;
    return r;
}

static HIMAGELIST set_images(HWND h, struct tv *t, int which, HIMAGELIST l)
{
    HIMAGELIST *p = which == TVSIL_STATE ? &t->sil : &t->il, old = *p;
    if (which != TVSIL_STATE && which != TVSIL_NORMAL)
        return NULL;
    *p = l;
    if (which == TVSIL_STATE && old && old == t->checks)
        t->checks = NULL;           /* the program's now */
    if (which == TVSIL_NORMAL) {
        if ((style(h) & TVS_CHECKBOXES) && !t->sil)
            check_boxes(h, t);
        t->indent = imax(t->indent, image_width(t));
        metrics(h, t);
    }
    t->stale = 1;
    update_scroll(h, t);
    if (ALIVE())
        redraw(h, t);
    return old;
}

static void scroll_down(HWND h, struct tv *t, WPARAM wp)
{
    int top = t->top, pg = imax(1, page(h, t) - 1);
    switch (LOWORD(wp)) {
    case SB_LINEUP: top--; break;
    case SB_LINEDOWN: top++; break;
    case SB_PAGEUP: top -= pg; break;
    case SB_PAGEDOWN: top += pg; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: top = HIWORD(wp); break;
    case SB_TOP: top = 0; break;
    case SB_BOTTOM: top = t->rows; break;
    default: return;
    }
    scroll_to(h, t, top, t->x);
}

static void scroll_across(HWND h, struct tv *t, WPARAM wp)
{
    RECT c;
    int x = t->x;
    GetClientRect(h, &c);
    switch (LOWORD(wp)) {
    case SB_LINELEFT: x -= 5; break;
    case SB_LINERIGHT: x += 5; break;
    case SB_PAGELEFT: x -= imax(5, c.right - 5); break;
    case SB_PAGERIGHT: x += imax(5, c.right - 5); break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: x = HIWORD(wp); break;
    case SB_LEFT: x = 0; break;
    case SB_RIGHT: x = t->across; break;
    default: return;
    }
    scroll_to(h, t, t->top, x);
}

static COLORREF swap_color(HWND h, struct tv *t, COLORREF *p, LPARAM c)
{
    COLORREF old = *p;
    *p = (COLORREF)c;
    redraw(h, t);
    return old;
}

LRESULT WINAPI treeview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tv *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) {
        relay(h, t, m, wp, lp);
        if (!ALIVE())
            return 0;
    }
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        t->root.state = TVIS_EXPANDED;
        t->root.kids = KIDS_AUTO;
        t->bk = t->fg = CLR_NONE;
        t->line = t->mark_color = CLR_DEFAULT;
        t->indent = 19;
        t->scroll_time = -1;
        SET_DATA(h, t);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        metrics(h, t);
        if (!(style(h) & TVS_NOTOOLTIPS))
            make_tip(h, t);
        return 0;
    case WM_DESTROY:
        if (t->edit) {
            t->ending = 1;
            t->edited = NULL;
        }
        t->sel = NULL;
        t->no_redraw = 1;
        delete_node(h, t, &t->root);
        if (ALIVE())
            end_tip(t);
        return 0;
    case WM_NCDESTROY:
        SET_DATA(h, NULL);
        if (t->checks)
            ImageList_Destroy(t->checks);
        if (t->bold)
            DeleteObject(t->bold);
        mem_free(t);
        return DefWindowProcA(h, m, wp, lp);
    case WM_SIZE:
        t->stale = 1;
        update_scroll(h, t);
        if (ALIVE())
            redraw(h, t);
        return 0;
    case WM_STYLECHANGED:
        if (wp == (WPARAM)GWL_STYLE && lp)
            change_style(h, t, ((const STYLESTRUCT *)lp)->styleOld, ((const STYLESTRUCT *)lp)->styleNew);
        return 0;
    case WM_SETREDRAW: {
        LRESULT r = DefWindowProcA(h, m, wp, lp);
        t->no_redraw = !wp;
        if (wp) {
            update_scroll(h, t);
            if (ALIVE())
                redraw(h, t);
        }
        return r;
    }
    case WM_SYSCOLORCHANGE:
        redraw(h, t);
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        t->font = (HFONT)wp;
        if (t->bold)
            DeleteObject(t->bold);
        t->bold = NULL;
        for (struct node *n = t->root.child; n; ) {
            n->width = 0;
            if (n->child)
                n = n->child;
            else {
                while (n->parent && !n->next)
                    n = n->parent;
                n = n->next;
            }
        }
        metrics(h, t);
        t->stale = 1;
        update_scroll(h, t);
        if (ALIVE() && lp)
            redraw(h, t);
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_SETFOCUS:
        if (t->sel) {
            redraw_item(h, t, t->sel);
            tv_event(h, t, EVENT_OBJECT_FOCUS, t->sel);
        } else if (t->root.child)
            select_node(h, t, node_at_row(t, t->top), 0x1000);  /* TVC_INTERNAL */
        if (!ALIVE())
            return 0;
        cc_notify(h, NM_SETFOCUS, NULL);
        return 0;
    case WM_KILLFOCUS:
        redraw_item(h, t, t->sel);
        if (t->edit)
            UpdateWindow(h);
        cc_notify(h, NM_KILLFOCUS, NULL);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        click(h, t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDBLCLK,
              m == WM_RBUTTONDOWN || m == WM_RBUTTONDBLCLK);
        return 0;
    case WM_KEYDOWN:
        key(h, t, wp);
        return 0;
    case WM_CHAR:
        type(h, t, (char)wp);
        return 1;
    case WM_TIMER:
        if (wp != EDIT_TIMER)
            break;
        KillTimer(h, EDIT_TIMER);
        if (t->sel && GetFocus() == h)
            edit_begin(h, t, t->sel);
        return 0;
    case WM_COMMAND:
        if ((HWND)lp == t->edit && t->edit && !t->ending) {
            if (HIWORD(wp) == EN_UPDATE && t->edited) {
                SetWindowLongA(t->edit, GWL_ID, 1);     /* the text was changed */
                edit_place(h, t);
            } else if (HIWORD(wp) == EN_KILLFOCUS) {
                edit_end(h, FALSE);
            }
        }
        return 0;
    case WM_NOTIFY:
        return t->tip && ((NMHDR *)lp)->hwndFrom == t->tip ? tip_notify(h, t, (NMHDR *)lp) : 0;
    case WM_VSCROLL: case WM_HSCROLL:
        edit_end(h, FALSE);
        if (!ALIVE())
            return 0;
        if (m == WM_VSCROLL)
            scroll_down(h, t, wp);
        else
            scroll_across(h, t, wp);
        return 0;
    case WM_MOUSEWHEEL:
        edit_end(h, FALSE);
        if (ALIVE())
            scroll_to(h, t, t->top - (short)HIWORD(wp) / WHEEL_DELTA * 3, t->x);
        return 0;

    case TVM_INSERTITEMA: return lp ? (LRESULT)insert(h, t, (const TVINSERTSTRUCTA *)lp) : 0;
    case TVM_INSERTITEMW: {
        if (!lp)
            return 0;
        TVINSERTSTRUCTA is;
        memcpy(&is, (const void *)lp, sizeof is);
        return wide_item(h, TVM_INSERTITEMA, &is.item, 0, (LPARAM)&is);
    }
    case TVM_GETITEMW: return lp ? wide_item(h, TVM_GETITEMA, (TVITEMA *)lp, 0, lp) : FALSE;
    case TVM_SETITEMW: {
        if (!lp)
            return FALSE;
        TVITEMA it;
        memcpy(&it, (const void *)lp, sizeof it);
        return wide_item(h, TVM_SETITEMA, &it, 0, (LPARAM)&it);
    }
    case TVM_DELETEITEM: {
        struct node *n = is_root_item((HTREEITEM)lp) ? &t->root : N(lp);
        return n && delete_item(h, t, n);
    }
    case TVM_EXPAND: {
        struct node *n = N(lp);
        if ((HTREEITEM)lp == TVI_ROOT)
            return TRUE;
        return n && expand(h, t, n, (UINT)wp, 0);
    }
    case TVM_GETITEMRECT: {
        RECT *r = (RECT *)lp;
        struct node *n = r ? N(*(HTREEITEM *)r) : NULL;
        if (!n || !row_rect(h, t, n, r))
            return FALSE;
        if (wp) {
            r->right = text_right(h, t, n);
            r->left = ALIVE() && N(n) ? text_left(h, t, n) : 0;
        }
        return TRUE;
    }
    case TVM_GETCOUNT: return t->count;
    case TVM_GETINDENT: return t->indent;
    case TVM_SETINDENT:
        t->indent = imax(t->texth + 2, (int)wp);
        t->stale = 1;
        update_scroll(h, t);
        redraw(h, t);
        return 0;
    case TVM_GETIMAGELIST: return (LRESULT)(wp == TVSIL_STATE ? t->sil : wp == TVSIL_NORMAL ? t->il : NULL);
    case TVM_SETIMAGELIST: return (LRESULT)set_images(h, t, (int)wp, (HIMAGELIST)lp);
    case TVM_GETNEXTITEM: return (LRESULT)get_next(t, N(lp), (UINT)wp);
    case TVM_SELECTITEM: {
        struct node *n = N(lp);
        if (lp && !n)
            return FALSE;
        switch (wp) {
        case TVGN_CARET: return select_node(h, t, n, TVC_UNKNOWN);
        case TVGN_DROPHILITE: return drop_on(h, t, n);
        case TVGN_FIRSTVISIBLE:
            if (n) {
                open_parents(h, t, n, 0);
                if (ALIVE() && N(n) && is_visible(n))
                    scroll_to(h, t, row_of(t, n), t->x);
            }
            return TRUE;
        }
        return FALSE;
    }
    case TVM_GETITEMA: return get_item(h, (TVITEMA *)lp);
    case TVM_SETITEMA: return set_item(h, t, (const TVITEMA *)lp);
    case TVM_GETITEMSTATE: {
        struct node *n = N(wp);
        return n ? n->state & lp : 0;
    }
    case TVM_HITTEST: {
        TVHITTESTINFO *hi = (TVHITTESTINFO *)lp;
        if (!hi)
            return 0;
        hi->hItem = (HTREEITEM)hit(h, t, hi->pt.x, hi->pt.y, &hi->flags);
        return (LRESULT)hi->hItem;
    }
    case TVM_ENSUREVISIBLE: {
        struct node *n = N(lp);
        return n && ensure_visible(h, t, n, 1);
    }
    case TVM_SORTCHILDREN: {
        struct order o = { NULL, 0 };
        return sort_children(h, t, is_root_item((HTREEITEM)lp) ? &t->root : N(lp), &o);
    }
    case TVM_SORTCHILDRENCB: {
        const TVSORTCB *s = (const TVSORTCB *)lp;
        if (!s)
            return FALSE;
        struct order o = { s->lpfnCompare, s->lParam };
        return sort_children(h, t, is_root_item(s->hParent) ? &t->root : N(s->hParent), &o);
    }
    case TVM_GETVISIBLECOUNT: return page(h, t);
    case TVM_GETITEMHEIGHT: return t->rowh;
    case TVM_SETITEMHEIGHT: {
        int old = t->rowh;
        t->own_rowh = (int)wp != -1;
        if (t->own_rowh)
            t->rowh = row_height(h, (short)wp);
        else
            metrics(h, t);
        update_scroll(h, t);
        redraw(h, t);
        return old;
    }
    case TVM_GETBKCOLOR: return t->bk;
    case TVM_SETBKCOLOR: return swap_color(h, t, &t->bk, lp);
    case TVM_GETTEXTCOLOR: return t->fg;
    case TVM_SETTEXTCOLOR: return swap_color(h, t, &t->fg, lp);
    case TVM_GETLINECOLOR: return t->line;
    case TVM_SETLINECOLOR: return swap_color(h, t, &t->line, lp);
    case TVM_GETINSERTMARKCOLOR: return t->mark_color;
    case TVM_SETINSERTMARKCOLOR: return swap_color(h, t, &t->mark_color, lp);
    case TVM_SETINSERTMARK:
        t->mark = N(lp);
        t->mark_after = wp != 0;
        redraw(h, t);
        return TRUE;
    case TVM_GETSCROLLTIME: return t->scroll_time;
    case TVM_SETSCROLLTIME: {
        int old = t->scroll_time;
        t->scroll_time = (int)wp;
        return old;
    }
    case TVM_GETUNICODEFORMAT: return t->unicode;
    case TVM_SETUNICODEFORMAT: {
        int old = t->unicode;
        t->unicode = wp != 0;
        return old;
    }
    case CCM_GETVERSION: return t->version;
    case CCM_SETVERSION: {
        int old = t->version;
        t->version = (int)wp;
        return old;
    }
    case TVM_GETTOOLTIPS: return (LRESULT)t->tip;
    case TVM_SETTOOLTIPS: {
        HWND old = t->tip;
        t->tip = (HWND)wp;
        return (LRESULT)old;
    }
    case TVM_GETISEARCHSTRINGA:
        if (lp)
            memcpy((char *)lp, t->ntyped ? t->typed : "", (unsigned)t->ntyped + 1);
        return t->ntyped;
    case TVM_GETISEARCHSTRINGW:
        if (lp)
            for (int i = 0; i <= t->ntyped; i++)
                MultiByteToWideChar(CP_ACP, 0, i < t->ntyped ? &t->typed[i] : "", 1, (LPWSTR)lp + i, 1);
        return t->ntyped;
    case TVM_CREATEDRAGIMAGE: return (LRESULT)drag_image(h, t, N(lp));
    case TVM_EDITLABELA: case TVM_EDITLABELW: {
        struct node *n = N(lp);
        return n ? (LRESULT)edit_begin(h, t, n) : 0;
    }
    case TVM_GETEDITCONTROL: return (LRESULT)t->edit;
    case TVM_ENDEDITLABELNOW: edit_end(h, wp != 0); return TRUE;
    }
    return DefWindowProcA(h, m, wp, lp);
}
