/* COMCTL32.DLL for win98rw: the tree view (SysTreeView32).
 *
 * Items are nodes linked to their parent, children and siblings; an
 * HTREEITEM is the node's address. Each keeps text (or a callback), the
 * normal and selected images, a state, an lParam and cChildren (for the
 * plus button before the children are added). The visible rows are the
 * expanded part of the tree, scrolled a row at a time. Lines, buttons and
 * lines at the root follow the TVS_* styles; TVS_CHECKBOXES uses state
 * images 1 and 2. Notifications: TVN_SELCHANGING/SELCHANGED,
 * TVN_ITEMEXPANDING/ITEMEXPANDED, TVN_GETDISPINFO, TVN_DELETEITEM,
 * TVN_KEYDOWN, NM_CLICK, NM_DBLCLK, NM_RCLICK, NM_RETURN, NM_CUSTOMDRAW.
 * Labels are not edited in place and items are not dragged.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define CB_TEXT ((char *)1)
struct node {
    struct node *parent, *child, *next, *prev;
    char *text;
    int image, selimage, children;
    UINT state;
    LPARAM lp;
    struct tv *owner;                   /* the tree it is in; NULL once deleted */
};
struct tv {
    struct node root;
    int count;
    struct node *sel, *drop, *first_vis;
    int top, rowh, indent;
    HIMAGELIST il, sil;
    HFONT font;
    COLORREF bk, fg;
    int in_scroll;
};

/* the item behind a handle a program gave, NULL when it is not one of this
 * tree's: an item it deleted, TVI_* constants, any other number */
static struct node *item(struct tv *t, HTREEITEM i)
{
    struct node *n = (struct node *)i;
    return !((u32)n & 3) && !IsBadReadPtr(n, sizeof *n) && n->owner == t ? n : NULL;
}
#define N(h) item(t, (HTREEITEM)(h))
static int is_root_item(HTREEITEM i) { return i == TVI_ROOT || !i; }

static const char *node_text(HWND h, struct node *n, char *buf, int len)
{
    if (n->text != CB_TEXT)
        return n->text ? n->text : "";
    NMTVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = TVIF_TEXT;
    d.item.hItem = (HTREEITEM)n;
    d.item.pszText = buf;
    d.item.cchTextMax = len;
    d.item.lParam = n->lp;
    d.item.state = n->state;
    buf[0] = 0;
    cc_notify(h, TVN_GETDISPINFOA, &d.hdr);
    if (!d.item.pszText || d.item.pszText == LPSTR_TEXTCALLBACKA)
        return "";
    if (d.hdr.code == TVN_GETDISPINFOW) {   /* the program answered in Unicode, and says so */
        char a[260] = "";
        WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)d.item.pszText, -1, a, sizeof a - 1, NULL, NULL);
        strncpy_(buf, a, (unsigned)len);
        return buf;
    }
    return d.item.pszText;
}

static int node_image(HWND h, struct node *n, int selected)
{
    int img = selected ? n->selimage : n->image;
    if (img != I_IMAGECALLBACK)
        return img;
    NMTVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = selected ? TVIF_SELECTEDIMAGE : TVIF_IMAGE;
    d.item.hItem = (HTREEITEM)n;
    d.item.lParam = n->lp;
    d.item.state = n->state;
    cc_notify(h, TVN_GETDISPINFOA, &d.hdr);
    return selected ? d.item.iSelectedImage : d.item.iImage;
}

static int has_children(HWND h, struct node *n)
{
    if (n->child)
        return 1;
    if (n->children == I_CHILDRENCALLBACK) {
        NMTVDISPINFOA d;
        memset(&d, 0, sizeof d);
        d.item.mask = TVIF_CHILDREN;
        d.item.hItem = (HTREEITEM)n;
        d.item.lParam = n->lp;
        cc_notify(h, TVN_GETDISPINFOA, &d.hdr);
        return d.item.cChildren > 0;
    }
    return n->children > 0;
}

static int depth(struct node *n)
{
    int d = 0;
    for (struct node *p = n->parent; p && p->parent; p = p->parent)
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

static struct node *prev_visible(struct tv *t, struct node *n)
{
    if (n->prev) {
        n = n->prev;
        while (n->child && (n->state & TVIS_EXPANDED)) {
            n = n->child;
            while (n->next)
                n = n->next;
        }
        return n;
    }
    return n->parent == &t->root ? NULL : n->parent;
}

static int is_visible(struct node *n)
{
    for (struct node *p = n->parent; p && p->parent; p = p->parent)
        if (!(p->state & TVIS_EXPANDED))
            return 0;
    return 1;
}

static int row_of(struct tv *t, struct node *n)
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
    while (c && row-- > 0)
        c = next_visible(c);
    return c;
}

static int visible_rows(struct tv *t)
{
    int r = 0;
    for (struct node *c = t->root.child; c; c = next_visible(c))
        r++;
    return r;
}

static int page(HWND h, struct tv *t)
{
    RECT c;
    GetClientRect(h, &c);
    return imax(1, c.bottom / imax(t->rowh, 1));
}

static void metrics(HWND h, struct tv *t)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    int cx = 0, cy = 0;
    if (t->il)
        ImageList_GetIconSize(t->il, &cx, &cy);
    t->rowh = imax(tm.tmHeight + 2, cy + 1);
    if (!t->indent)
        t->indent = 19;
}

static void update_scroll(HWND h, struct tv *t)
{
    if (t->in_scroll)
        return;
    t->in_scroll = 1;
    int total = visible_rows(t), pg = page(h, t);
    if (t->top > imax(0, total - pg))
        t->top = imax(0, total - pg);
    int need = total > pg && !(GetWindowLongA(h, GWL_STYLE) & TVS_NOSCROLL);
    ShowScrollBar(h, SB_VERT, need);
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, total - 1, (UINT)pg, t->top, 0 };
    if (need)       /* a range to scroll shows the bar (TVS_NOSCROLL) */
        SetScrollInfo(h, SB_VERT, &si, TRUE);
    t->in_scroll = 0;
}

static void scroll_to(HWND h, struct tv *t, int top)
{
    top = imax(0, imin(top, visible_rows(t) - page(h, t)));
    if (top != t->top) {
        t->top = top;
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
    }
}

static void ensure_visible(HWND h, struct tv *t, struct node *n)
{
    if (!n)
        return;
    for (struct node *p = n->parent; p && p->parent; p = p->parent)
        if (!(p->state & TVIS_EXPANDED))
            SendMessageA(h, TVM_EXPAND, TVE_EXPAND, (LPARAM)p);
    int r = row_of(t, n), pg = page(h, t);
    if (r < t->top)
        scroll_to(h, t, r);
    else if (r >= t->top + pg)
        scroll_to(h, t, r - pg + 1);
}

/* where the parts of a row start: lines/buttons, check box, image, text */
static int text_left(HWND h, struct tv *t, struct node *n, int *imgx, int *chkx)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int x = depth(n) * t->indent;
    if (st & TVS_LINESATROOT)
        x += t->indent;
    *chkx = -1;
    if (t->sil && (n->state & TVIS_STATEIMAGEMASK)) {
        /* the program's own state images (TVSIL_STATE) */
        int cx, cy;
        ImageList_GetIconSize(t->sil, &cx, &cy);
        *chkx = x + 1;
        x += cx + 3;
    } else if (st & TVS_CHECKBOXES) {
        *chkx = x + 2;
        x += 16;
    }
    *imgx = -1;
    if (t->il) {
        int cx, cy;
        ImageList_GetIconSize(t->il, &cx, &cy);
        *imgx = x + 1;
        x += cx + 3;
    }
    return x + 1;
}

static int text_w(HWND h, struct tv *t, const char *s)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return sz.cx;
}

static void dotted(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    if (x0 == x1)
        for (int y = y0 + ((y0 ^ x0) & 1); y < y1; y += 2)
            SetPixel(dc, x0, y, c);
    else
        for (int x = x0 + ((x0 ^ y0) & 1); x < x1; x += 2)
            SetPixel(dc, x, y0, c);
}

static void paint(HWND h, struct tv *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HBRUSH bk = CreateSolidBrush(t->bk);
    FillRect(dc, &c, bk);
    DeleteObject(bk);
    HGDIOBJ of = SelectObject(dc, t->font ? t->font : cc_font());
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int focus = GetFocus() == h;
    COLORREF line = GetSysColor(COLOR_GRAYTEXT);
    NMTVCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.dwDrawStage = CDDS_PREPAINT;
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = c;
    LRESULT cdr = cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
    struct node *n = node_at_row(t, t->top);
    for (int y = 0; n && y < c.bottom; n = next_visible(n), y += t->rowh) {
        int imgx, chkx, tx = text_left(h, t, n, &imgx, &chkx);
        int d = depth(n), half = t->indent / 2, my = y + t->rowh / 2;
        int bx = d * t->indent + ((st & TVS_LINESATROOT) ? t->indent : 0) - half;  /* button centre */
        /* lines: through each ancestor level that has a following sibling */
        if (st & TVS_HASLINES) {
            int lv = d - 1;
            for (struct node *p = n->parent; p && p->parent; p = p->parent, lv--) {
                int px = lv * t->indent + ((st & TVS_LINESATROOT) ? t->indent : 0) - half;
                if (p->next && px >= 0)
                    dotted(dc, px, y, px, y + t->rowh, line);
            }
            if (bx >= 0 && (d || (st & TVS_LINESATROOT))) {
                dotted(dc, bx, my, bx + half + 1, my, line);
                dotted(dc, bx, (n->prev || n->parent != &t->root) ? y : my, bx, n->next ? y + t->rowh : my + 1, line);
            }
        }
        if ((st & TVS_HASBUTTONS) && bx >= 0 && (d || (st & TVS_LINESATROOT)) && has_children(h, n)) {
            RECT b = { bx - 4, my - 4, bx + 5, my + 5 };
            FillRect(dc, &b, GetSysColorBrush(COLOR_WINDOW));
            FrameRect(dc, &b, GetSysColorBrush(COLOR_GRAYTEXT));
            HPEN p = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWTEXT));
            HGDIOBJ op = SelectObject(dc, p);
            MoveToEx(dc, bx - 2, my, NULL);
            LineTo(dc, bx + 3, my);
            if (!(n->state & TVIS_EXPANDED)) {
                MoveToEx(dc, bx, my - 2, NULL);
                LineTo(dc, bx, my + 3);
            }
            SelectObject(dc, op);
            DeleteObject(p);
        }
        if (chkx >= 0 && t->sil && (n->state & TVIS_STATEIMAGEMASK)) {
            int cx, cy;
            ImageList_GetIconSize(t->sil, &cx, &cy);
            ImageList_Draw(t->sil, (int)((n->state & TVIS_STATEIMAGEMASK) >> 12), dc, chkx, my - cy / 2,
                           ILD_TRANSPARENT);
        } else if (chkx >= 0) {
            RECT b = { chkx, my - 6, chkx + 13, my + 7 };
            DrawFrameControl(dc, &b, DFC_BUTTON,
                             DFCS_BUTTONCHECK | (((n->state & TVIS_STATEIMAGEMASK) >> 12) == 2 ? DFCS_CHECKED : 0));
        }
        int selected = n == t->sel;
        if (imgx >= 0) {
            int cx, cy;
            ImageList_GetIconSize(t->il, &cx, &cy);
            int img = node_image(h, n, selected);
            if (img >= 0)
                ImageList_Draw(t->il, img, dc, imgx, my - cy / 2, ILD_TRANSPARENT | (n->state & TVIS_OVERLAYMASK));
        }
        char buf[260];
        const char *s = node_text(h, n, buf, sizeof buf);
        RECT tr = { tx, y, tx + text_w(h, t, s) + 4, y + t->rowh };
        int hl = (selected && (focus || (st & TVS_SHOWSELALWAYS))) || n == t->drop || (n->state & TVIS_DROPHILITED);
        COLORREF fg = t->fg, tbk = CLR_NONE;
        if (cdr & CDRF_NOTIFYITEMDRAW) {
            cd.nmcd.dwDrawStage = CDDS_ITEMPREPAINT;
            cd.nmcd.rc = tr;
            cd.nmcd.dwItemSpec = (DWORD_PTR)n;
            cd.nmcd.uItemState = selected ? CDIS_SELECTED : 0;
            cd.nmcd.lItemlParam = n->lp;
            cd.clrText = fg;
            cd.clrTextBk = t->bk;
            cd.iLevel = d;
            LRESULT r = cc_notify(h, NM_CUSTOMDRAW, &cd.nmcd.hdr);
            if (r & CDRF_SKIPDEFAULT)
                continue;
            fg = cd.clrText;
            if (cd.clrTextBk != t->bk)
                tbk = cd.clrTextBk;
        }
        if (hl) {
            HBRUSH b = CreateSolidBrush(GetSysColor(focus || n == t->drop ? COLOR_HIGHLIGHT : COLOR_3DFACE));
            FillRect(dc, &tr, b);
            DeleteObject(b);
            fg = GetSysColor(focus || n == t->drop ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT);
        } else if (tbk != CLR_NONE) {
            HBRUSH b = CreateSolidBrush(tbk);
            FillRect(dc, &tr, b);
            DeleteObject(b);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, fg);
        RECT tt = tr;
        tt.left += 2;
        DrawTextA(dc, s, -1, &tt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (selected && focus)
            DrawFocusRect(dc, &tr);
    }
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

/* ------------------------------------------------------------- items */

static void notify_tv(HWND h, UINT code, UINT action, struct node *old, struct node *nw, NMTREEVIEWA *out)
{
    NMTREEVIEWA n;
    if (!out)
        out = &n;
    memset(out, 0, sizeof *out);
    out->action = action;
    if (old) {
        out->itemOld.mask = TVIF_HANDLE | TVIF_PARAM | TVIF_STATE;
        out->itemOld.hItem = (HTREEITEM)old;
        out->itemOld.lParam = old->lp;
        out->itemOld.state = old->state;
    }
    if (nw) {
        out->itemNew.mask = TVIF_HANDLE | TVIF_PARAM | TVIF_STATE;
        out->itemNew.hItem = (HTREEITEM)nw;
        out->itemNew.lParam = nw->lp;
        out->itemNew.state = nw->state;
    }
}

static LRESULT send_tv(HWND h, UINT code, UINT action, struct node *old, struct node *nw)
{
    NMTREEVIEWA n;
    notify_tv(h, code, action, old, nw, &n);
    return cc_notify(h, code, &n.hdr);
}

static int select_node(HWND h, struct tv *t, struct node *n, UINT cause)
{
    if (n == t->sel)
        return 1;
    if (send_tv(h, TVN_SELCHANGINGA, cause, t->sel, n))
        return 0;
    /* the program may delete items in any notification */
    if (n && !N(n))
        return 0;
    struct node *old = t->sel;
    if (old)
        old->state &= ~TVIS_SELECTED;
    t->sel = n;
    if (n) {
        n->state |= TVIS_SELECTED;
        ensure_visible(h, t, n);
    }
    InvalidateRect(h, NULL, TRUE);
    send_tv(h, TVN_SELCHANGEDA, cause, N(old), N(n));
    return 1;
}

static int expand(HWND h, struct tv *t, struct node *n, UINT code)
{
    if (!n || n == &t->root)
        return FALSE;
    int open = (n->state & TVIS_EXPANDED) != 0, want;
    switch (code & 3) {
    case TVE_EXPAND: want = 1; break;
    case TVE_COLLAPSE: want = 0; break;
    case TVE_TOGGLE: want = !open; break;
    default: return FALSE;
    }
    if (want == open && !(code & TVE_COLLAPSERESET))
        return TRUE;
    UINT act = want ? TVE_EXPAND : TVE_COLLAPSE;
    if (!(n->state & TVIS_EXPANDEDONCE) || !want) {
        if (send_tv(h, TVN_ITEMEXPANDINGA, act, NULL, n) || !N(n))
            return FALSE;
    }
    if (want)
        n->state |= TVIS_EXPANDED | TVIS_EXPANDEDONCE;
    else
        n->state &= ~TVIS_EXPANDED;
    if (!want && (code & TVE_COLLAPSERESET)) {
        while (n->child)
            SendMessageA(h, TVM_DELETEITEM, 0, (LPARAM)n->child);
        n->state &= ~TVIS_EXPANDEDONCE;
    }
    /* the selection inside a collapsed branch moves up to it */
    if (!want && t->sel && !is_visible(t->sel))
        select_node(h, t, n, TVC_UNKNOWN);
    update_scroll(h, t);
    InvalidateRect(h, NULL, TRUE);
    if (N(n))
        send_tv(h, TVN_ITEMEXPANDEDA, act, NULL, n);
    return TRUE;
}

static void set_node(HWND h, struct tv *t, struct node *n, const TVITEMA *it)
{
    if (it->mask & TVIF_TEXT) {
        if (n->text && n->text != CB_TEXT)
            mem_free(n->text);
        n->text = !it->pszText || it->pszText == LPSTR_TEXTCALLBACKA ? CB_TEXT : cc_strdup(it->pszText);
    }
    if (it->mask & TVIF_IMAGE)
        n->image = it->iImage;
    if (it->mask & TVIF_SELECTEDIMAGE)
        n->selimage = it->iSelectedImage;
    if (it->mask & TVIF_PARAM)
        n->lp = it->lParam;
    if (it->mask & TVIF_CHILDREN)
        n->children = it->cChildren;
    if (it->mask & TVIF_STATE) {
        UINT mask = it->stateMask & ~TVIS_SELECTED;
        n->state = (n->state & ~mask) | (it->state & mask);
        if ((it->stateMask & TVIS_SELECTED) && (it->state & TVIS_SELECTED))
            select_node(h, t, n, TVC_UNKNOWN);
    }
}

static void unlink_node(struct node *n)
{
    if (n->prev)
        n->prev->next = n->next;
    else if (n->parent)
        n->parent->child = n->next;
    if (n->next)
        n->next->prev = n->prev;
    n->prev = n->next = NULL;
}

static void link_after(struct node *parent, struct node *after, struct node *n)
{
    n->parent = parent;
    if (!after) {
        n->next = parent->child;
        n->prev = NULL;
        if (parent->child)
            parent->child->prev = n;
        parent->child = n;
    } else {
        n->prev = after;
        n->next = after->next;
        if (after->next)
            after->next->prev = n;
        after->next = n;
    }
}

static struct node *insert(HWND h, struct tv *t, const TVINSERTSTRUCTA *is)
{
    if (!is)
        return NULL;
    struct node *parent = is_root_item(is->hParent) ? &t->root : N(is->hParent);
    struct node *n = mem_alloc(sizeof *n);
    if (!parent || !n) {
        mem_free(n);
        return NULL;
    }
    n->owner = t;
    set_node(h, t, n, &is->item);
    struct node *after = NULL, *last = parent->child;
    while (last && last->next)
        last = last->next;
    if (is->hInsertAfter == TVI_FIRST)
        after = NULL;
    else if (is->hInsertAfter == TVI_LAST || !is->hInsertAfter)
        after = last;
    else if (is->hInsertAfter == TVI_SORT) {
        char a[260], b[260];
        const char *s = node_text(h, n, a, sizeof a);
        after = NULL;
        for (struct node *c = parent->child; c; c = c->next) {
            if (stricmp_(node_text(h, c, b, sizeof b), s) > 0)
                break;
            after = c;
        }
    } else {
        after = N(is->hInsertAfter);
        if (!after || after->parent != parent)
            after = last;
    }
    link_after(parent, after, n);
    if ((GetWindowLongA(h, GWL_STYLE) & TVS_CHECKBOXES) && !(n->state & TVIS_STATEIMAGEMASK))
        n->state |= INDEXTOSTATEIMAGEMASK(1);
    t->count++;
    if (is_visible(n)) {
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
    } else if (parent != &t->root && parent->child == n && !parent->next) {
        InvalidateRect(h, NULL, TRUE);  /* the parent's button appears */
    }
    return n;
}

static void delete_node(HWND h, struct tv *t, struct node *n)
{
    while (n->child)
        delete_node(h, t, n->child);
    if (n == &t->root)
        return;
    send_tv(h, TVN_DELETEITEMA, 0, n, NULL);
    if (t->sel == n) {
        /* the selection moves to a neighbour, as Windows does */
        struct node *to = n->next ? n->next : n->prev ? n->prev : n->parent != &t->root ? n->parent : NULL;
        t->sel = NULL;
        unlink_node(n);
        if (to && IsWindow(h))
            select_node(h, t, to, TVC_UNKNOWN);
    } else {
        unlink_node(n);
    }
    if (t->drop == n)
        t->drop = NULL;
    n->owner = NULL;
    if (n->text && n->text != CB_TEXT)
        mem_free(n->text);
    mem_free(n);
    t->count--;
}

static struct node *get_next(struct tv *t, struct node *n, UINT code)
{
    switch (code) {
    case TVGN_ROOT: return t->root.child;
    case TVGN_CARET: return t->sel;
    case TVGN_DROPHILITE: return t->drop;
    case TVGN_FIRSTVISIBLE: return node_at_row(t, t->top);
    case TVGN_LASTVISIBLE: {
        struct node *c = t->root.child, *l = NULL;
        for (; c; c = next_visible(c))
            l = c;
        return l;
    }
    }
    if (!n)
        return code == TVGN_CHILD ? t->root.child : NULL;
    switch (code) {
    case TVGN_NEXT: return n->next;
    case TVGN_PREVIOUS: return n->prev;
    case TVGN_PARENT: return n->parent == &t->root ? NULL : n->parent;
    case TVGN_CHILD: return n->child;
    case TVGN_NEXTVISIBLE: return is_visible(n) ? next_visible(n) : NULL;
    case TVGN_PREVIOUSVISIBLE: return is_visible(n) ? prev_visible(t, n) : NULL;
    }
    return NULL;
}

static int sort_children(HWND h, struct tv *t, struct node *p, PFNTVCOMPARE cmp, LPARAM data, int recurse)
{
    /* insertion sort of the sibling list */
    struct node *sorted = NULL;
    while (p->child) {
        struct node *n = p->child;
        unlink_node(n);
        struct node *after = NULL;
        char a[260], b[260];
        for (struct node *c = sorted; c; c = c->next) {
            int r = cmp ? cmp(n->lp, c->lp, data)
                        : stricmp_(node_text(h, n, a, sizeof a), node_text(h, c, b, sizeof b));
            if (r < 0)
                break;
            after = c;
        }
        struct node tmp;
        tmp.child = sorted;
        link_after(&tmp, after, n);
        sorted = tmp.child;
    }
    p->child = sorted;
    for (struct node *c = sorted; c; c = c->next) {
        c->parent = p;
        if (recurse && c->child)
            sort_children(h, t, c, cmp, data, 1);
    }
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static struct node *hit(HWND h, struct tv *t, int x, int y, UINT *flags)
{
    RECT c;
    GetClientRect(h, &c);
    *flags = 0;
    if (y < 0) { *flags = TVHT_ABOVE; return NULL; }
    if (y >= c.bottom) { *flags = TVHT_BELOW; return NULL; }
    if (x < 0) { *flags = TVHT_TOLEFT; return NULL; }
    if (x >= c.right) { *flags = TVHT_TORIGHT; return NULL; }
    struct node *n = node_at_row(t, t->top + y / imax(t->rowh, 1));
    if (!n) {
        *flags = TVHT_NOWHERE;
        return NULL;
    }
    int imgx, chkx, tx = text_left(h, t, n, &imgx, &chkx);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int bx = depth(n) * t->indent + ((st & TVS_LINESATROOT) ? t->indent : 0) - t->indent / 2;
    char buf[260];
    int tw = text_w(h, t, node_text(h, n, buf, sizeof buf)) + 4;
    if (x >= tx && x < tx + tw)
        *flags = TVHT_ONITEMLABEL;
    else if (imgx >= 0 && x >= imgx && x < tx)
        *flags = TVHT_ONITEMICON;
    else if (chkx >= 0 && x >= chkx && x < chkx + 14)
        *flags = TVHT_ONITEMSTATEICON;
    else if ((st & TVS_HASBUTTONS) && x >= bx - 6 && x <= bx + 6 && has_children(h, n))
        *flags = TVHT_ONITEMBUTTON;
    else if (x < tx)
        *flags = TVHT_ONITEMINDENT;
    else
        *flags = TVHT_ONITEMRIGHT;
    return n;
}

static void click(HWND h, struct tv *t, int x, int y, int dbl, int right)
{
    UINT fl;
    struct node *n = hit(h, t, x, y, &fl);
    if (GetFocus() != h)
        SetFocus(h);
    if (right) {
        cc_notify(h, dbl ? NM_RDBLCLK : NM_RCLICK, NULL);
        return;
    }
    if (n && fl == TVHT_ONITEMBUTTON) {
        expand(h, t, n, TVE_TOGGLE);
        return;
    }
    if (n && fl == TVHT_ONITEMSTATEICON && (GetWindowLongA(h, GWL_STYLE) & TVS_CHECKBOXES)) {
        UINT img = (n->state & TVIS_STATEIMAGEMASK) >> 12;
        n->state = (n->state & ~TVIS_STATEIMAGEMASK) | INDEXTOSTATEIMAGEMASK(img == 2 ? 1 : 2);
        InvalidateRect(h, NULL, FALSE);
    }
    if (cc_notify(h, dbl ? NM_DBLCLK : NM_CLICK, NULL) || (n && !N(n)))
        return;
    if (!n || (fl & (TVHT_ONITEMRIGHT | TVHT_ONITEMINDENT)))
        if (!(GetWindowLongA(h, GWL_STYLE) & TVS_FULLROWSELECT) || !n)
            return;
    if (dbl) {
        expand(h, t, n, TVE_TOGGLE);
        return;
    }
    select_node(h, t, n, TVC_BYMOUSE);
}

static void key(HWND h, struct tv *t, WPARAM vk)
{
    NMTVKEYDOWN k;
    memset(&k, 0, sizeof k);
    k.wVKey = (WORD)vk;
    if (cc_notify(h, TVN_KEYDOWN, &k.hdr))
        return;
    struct node *s = t->sel, *to = NULL;
    if (!s) {
        if (t->root.child && vk != VK_RETURN)
            select_node(h, t, t->root.child, TVC_BYKEYBOARD);
        return;
    }
    switch (vk) {
    case VK_UP: to = prev_visible(t, s); break;
    case VK_DOWN: to = next_visible(s); break;
    case VK_HOME: to = t->root.child; break;
    case VK_END: to = get_next(t, NULL, TVGN_LASTVISIBLE); break;
    case VK_PRIOR: case VK_NEXT: {
        int r = row_of(t, s) + (vk == VK_NEXT ? page(h, t) - 1 : 1 - page(h, t));
        r = imax(0, imin(r, visible_rows(t) - 1));
        to = node_at_row(t, r);
        break;
    }
    case VK_LEFT:
        if ((s->state & TVIS_EXPANDED) && s->child)
            expand(h, t, s, TVE_COLLAPSE);
        else if (s->parent != &t->root)
            to = s->parent;
        break;
    case VK_RIGHT:
        if (has_children(h, s)) {
            if (!(s->state & TVIS_EXPANDED))
                expand(h, t, s, TVE_EXPAND);
            else
                to = s->child;
        }
        break;
    case VK_ADD: expand(h, t, s, TVE_EXPAND); break;
    case VK_SUBTRACT: expand(h, t, s, TVE_COLLAPSE); break;
    case VK_SPACE:
        if (GetWindowLongA(h, GWL_STYLE) & TVS_CHECKBOXES) {
            UINT img = (s->state & TVIS_STATEIMAGEMASK) >> 12;
            s->state = (s->state & ~TVIS_STATEIMAGEMASK) | INDEXTOSTATEIMAGEMASK(img == 2 ? 1 : 2);
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    case VK_RETURN: cc_notify(h, NM_RETURN, NULL); break;
    }
    if (to)
        select_node(h, t, to, TVC_BYKEYBOARD);
}

LRESULT WINAPI treeview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tv *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        t->root.state = TVIS_EXPANDED;
        t->bk = GetSysColor(COLOR_WINDOW);
        t->fg = GetSysColor(COLOR_WINDOWTEXT);
        SET_DATA(h, t);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        metrics(h, t);
        return 0;
    case WM_NCDESTROY:
        delete_node(h, t, &t->root);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_SIZE:
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_STYLECHANGED:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        t->font = (HFONT)wp;
        metrics(h, t);
        update_scroll(h, t);
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        cc_notify(h, m == WM_SETFOCUS ? NM_SETFOCUS : NM_KILLFOCUS, NULL);
        InvalidateRect(h, NULL, TRUE);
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
    case WM_CHAR: {
        if (wp <= ' ')
            return 0;
        /* type-ahead: the next visible item starting with the letter */
        char ch = (char)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(BYTE)wp), b[260];
        struct node *s = t->sel ? next_visible(t->sel) : t->root.child;
        for (int k = 0; k < 2; k++, s = t->root.child)
            for (struct node *n = s; n; n = next_visible(n)) {
                const char *x = node_text(h, n, b, sizeof b);
                if (*x && (char)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(BYTE)*x) == ch) {
                    select_node(h, t, n, TVC_BYKEYBOARD);
                    return 0;
                }
            }
        return 0;
    }
    case WM_VSCROLL: {
        int top = t->top, pg = page(h, t);
        switch (LOWORD(wp)) {
        case SB_LINEUP: top--; break;
        case SB_LINEDOWN: top++; break;
        case SB_PAGEUP: top -= pg; break;
        case SB_PAGEDOWN: top += pg; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: top = (short)HIWORD(wp); break;
        case SB_TOP: top = 0; break;
        case SB_BOTTOM: top = visible_rows(t); break;
        }
        scroll_to(h, t, top);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll_to(h, t, t->top - (short)HIWORD(wp) / WHEEL_DELTA * 3);
        return 0;

    case TVM_INSERTITEMA: return (LRESULT)insert(h, t, (const TVINSERTSTRUCTA *)lp);
    case TVM_DELETEITEM:
        if (is_root_item((HTREEITEM)lp)) {
            delete_node(h, t, &t->root);
            t->sel = NULL;
            t->top = 0;
        } else {
            struct node *n = N(lp);
            if (!n)
                return FALSE;
            delete_node(h, t, n);
        }
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TVM_EXPAND: return expand(h, t, N(lp), (UINT)wp);
    case TVM_GETITEMRECT: {
        RECT *r = (RECT *)lp;
        if (!r)
            return FALSE;
        struct node *n = N(*(HTREEITEM *)r);
        if (!n || !is_visible(n))
            return FALSE;
        int row = row_of(t, n) - t->top;
        RECT c;
        GetClientRect(h, &c);
        r->top = row * t->rowh;
        r->bottom = r->top + t->rowh;
        if (wp) {
            int imgx, chkx;
            char b[260];
            r->left = text_left(h, t, n, &imgx, &chkx);
            r->right = r->left + text_w(h, t, node_text(h, n, b, sizeof b)) + 4;
        } else {
            r->left = 0;
            r->right = c.right;
        }
        return TRUE;
    }
    case TVM_GETCOUNT: return t->count;
    case TVM_GETINDENT: return t->indent;
    case TVM_SETINDENT: t->indent = imax(16, (int)wp); InvalidateRect(h, NULL, TRUE); return 0;
    case TVM_GETIMAGELIST: return (LRESULT)(wp == TVSIL_STATE ? t->sil : t->il);
    case TVM_SETIMAGELIST: {
        HIMAGELIST *p = wp == TVSIL_STATE ? &t->sil : &t->il, o = *p;
        *p = (HIMAGELIST)lp;
        metrics(h, t);
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case TVM_GETNEXTITEM: return (LRESULT)get_next(t, N(lp), (UINT)wp);
    case TVM_SELECTITEM:
        switch (wp & 0xFF) {
        case TVGN_CARET: return lp && !N(lp) ? FALSE : select_node(h, t, N(lp), TVC_UNKNOWN);
        case TVGN_DROPHILITE:
            t->drop = N(lp);
            InvalidateRect(h, NULL, TRUE);
            return TRUE;
        case TVGN_FIRSTVISIBLE: {
            struct node *n = N(lp);
            if (n) {
                ensure_visible(h, t, n);
                scroll_to(h, t, row_of(t, n));
            }
            return TRUE;
        }
        }
        return FALSE;
    case TVM_GETITEMA: {
        TVITEMA *it = (TVITEMA *)lp;
        if (!it || !it->hItem || is_root_item(it->hItem))
            return FALSE;
        struct node *n = N(it->hItem);
        if (!n)
            return FALSE;
        if ((it->mask & TVIF_TEXT) && it->pszText && it->cchTextMax > 0) {
            /* what the program leaves to its parent is asked for here too */
            char b[260];
            const char *x = node_text(h, n, b, sizeof b);
            if (x != it->pszText)
                strncpy_(it->pszText, x, (unsigned)it->cchTextMax);
            if (!(n = N(it->hItem)))
                return FALSE;
        }
        if (it->mask & TVIF_IMAGE)
            it->iImage = node_image(h, n, 0);
        if (it->mask & TVIF_SELECTEDIMAGE)
            it->iSelectedImage = node_image(h, n, 1);
        if (!(n = N(it->hItem)))
            return FALSE;
        it->lParam = n->lp;         /* programs read it without TVIF_PARAM */
        if (it->mask & TVIF_STATE)
            it->state = n->state & (it->stateMask ? it->stateMask : 0xFFFFFFFF);
        if (it->mask & TVIF_CHILDREN)
            it->cChildren = n->child ? 1 : n->children == I_CHILDRENCALLBACK ? has_children(h, n) : n->children;
        return TRUE;
    }
    case TVM_SETITEMA: {
        const TVITEMA *it = (const TVITEMA *)lp;
        if (!it || !it->hItem || is_root_item(it->hItem))
            return FALSE;
        struct node *n = N(it->hItem);
        if (!n)
            return FALSE;
        set_node(h, t, n, it);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TVM_HITTEST: {
        TVHITTESTINFO *hi = (TVHITTESTINFO *)lp;
        if (!hi)
            return 0;
        hi->hItem = (HTREEITEM)hit(h, t, hi->pt.x, hi->pt.y, &hi->flags);
        return (LRESULT)hi->hItem;
    }
    case TVM_ENSUREVISIBLE: ensure_visible(h, t, N(lp)); return TRUE;
    case TVM_SORTCHILDREN: {
        struct node *p = is_root_item((HTREEITEM)lp) ? &t->root : N(lp);
        return p && sort_children(h, t, p, NULL, 0, (int)wp);
    }
    case TVM_SORTCHILDRENCB: {
        const TVSORTCB *s = (const TVSORTCB *)lp;
        if (!s)
            return FALSE;
        struct node *p = is_root_item(s->hParent) ? &t->root : N(s->hParent);
        return p && sort_children(h, t, p, s->lpfnCompare, s->lParam, (int)wp);
    }
    case TVM_GETVISIBLECOUNT: return page(h, t);
    case TVM_GETITEMHEIGHT: return t->rowh;
    case TVM_SETITEMHEIGHT: {
        int o = t->rowh;
        if ((int)wp > 0)
            t->rowh = (int)wp;
        else
            metrics(h, t);
        update_scroll(h, t);
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case TVM_GETBKCOLOR: return t->bk;
    case TVM_SETBKCOLOR: {
        COLORREF o = t->bk;
        t->bk = (int)lp == -1 ? GetSysColor(COLOR_WINDOW) : (COLORREF)lp;
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case TVM_GETTEXTCOLOR: return t->fg;
    case TVM_SETTEXTCOLOR: {
        COLORREF o = t->fg;
        t->fg = (int)lp == -1 ? GetSysColor(COLOR_WINDOWTEXT) : (COLORREF)lp;
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case TVM_GETISEARCHSTRINGA: case TVM_EDITLABELA: case TVM_GETEDITCONTROL: case TVM_CREATEDRAGIMAGE:
    case TVM_ENDEDITLABELNOW: case TVM_SETTOOLTIPS: case TVM_GETTOOLTIPS: case TVM_SETINSERTMARK:
    case TVM_SETSCROLLTIME: case TVM_GETSCROLLTIME:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
