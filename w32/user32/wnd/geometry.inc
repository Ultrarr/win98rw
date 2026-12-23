/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------------ geometry */

static int has_caption(struct wnd *w) { return (w->style & WS_CAPTION) == WS_CAPTION; }
static int cap_h(struct wnd *w) { return w->exstyle & WS_EX_TOOLWINDOW ? 14 : 18; }

/* WS_EX_WINDOWEDGE is the system's to set, by the frame the window has: a
 * program that asks for it or takes it away is not heard (Windows 98 SE) */
static DWORD edge_ex(DWORD style, DWORD ex)
{
    int frame = (style & (WS_DLGFRAME | WS_THICKFRAME)) &&
                (!(ex & WS_EX_STATICEDGE) || !(style & (WS_CHILD | WS_POPUP)));
    return (ex & WS_EX_DLGMODALFRAME) || frame ? ex | WS_EX_WINDOWEDGE : ex & ~WS_EX_WINDOWEDGE;
}

static int border_w(struct wnd *w)
{
    if (w->style & WS_THICKFRAME) return 4;
    if ((w->style & WS_DLGFRAME) || (w->exstyle & WS_EX_DLGMODALFRAME)) return 3;
    if (w->style & WS_BORDER) return 1;
    return 0;
}

void frame_metrics(struct wnd *w, int *border, int *caption)
{
    *border = border_w(w);
    *caption = has_caption(w) ? cap_h(w) : 0;
}

/* the standard client area of w for the window rectangle wr (any
 * coordinates): what DefWindowProc answers to WM_NCCALCSIZE */
static void std_client(struct wnd *w, const RECT *wr, RECT *c)
{
    *c = *wr;
    int b = border_w(w) + (w->exstyle & WS_EX_CLIENTEDGE ? 2 : 0) + (w->exstyle & WS_EX_STATICEDGE ? 1 : 0);
    c->left += b; c->right -= b; c->top += b; c->bottom -= b;
    if (has_caption(w))
        c->top += cap_h(w);
    c->top += menu_bar_height(w, wr->right - wr->left - 2 * border_w(w));
    if (w->style & WS_VSCROLL) c->right -= GetSystemMetrics(SM_CXVSCROLL);
    if (w->style & WS_HSCROLL) c->bottom -= GetSystemMetrics(SM_CYHSCROLL);
    if (c->right < c->left) c->right = c->left;
    if (c->bottom < c->top) c->bottom = c->top;
}

/* The client area cr of w for its window rectangle wr, as the window's
 * procedure has it (WM_NCCALCSIZE: a program may take the frame for its
 * own, as Winamp does). old_wr/old_cr: where it is before a move or
 * resize (NULL: it is new or only its style changed). Coordinates in the
 * message are the parent's client area's, ours are the screen's. cr may be
 * &w->cr; returns 0, with cr untouched, when the window is gone. */
static int client_for(struct wnd *w, const RECT *wr, const RECT *old_wr, const RECT *old_cr, WINDOWPOS *pos, RECT *cr)
{
    HWND h = w->h;
    int dx = w->parent ? w->parent->cr.left : 0, dy = w->parent ? w->parent->cr.top : 0;
    RECT c;
    if (!w->proc || w->proc == DefWindowProcA) {
        std_client(w, wr, &c);
        *cr = c;
        return 1;
    }
    if (old_wr && old_cr) {
        NCCALCSIZE_PARAMS p;
        WINDOWPOS wp;
        memset(&wp, 0, sizeof wp);
        if (pos)
            wp = *pos;
        p.rgrc[0] = *wr;
        p.rgrc[1] = *old_wr;
        p.rgrc[2] = *old_cr;
        for (int i = 0; i < 3; i++)
            rc_off(&p.rgrc[i], -dx, -dy);
        p.lppos = &wp;
        SendMessageA(h, WM_NCCALCSIZE, TRUE, (LPARAM)&p);
        c = p.rgrc[0];
    } else {
        c = *wr;
        rc_off(&c, -dx, -dy);
        SendMessageA(h, WM_NCCALCSIZE, FALSE, (LPARAM)&c);
    }
    if (!W(h))
        return 0;
    rc_off(&c, dx, dy);
    if (c.right < c.left) c.right = c.left;
    if (c.bottom < c.top) c.bottom = c.top;
    *cr = c;
    return 1;
}

void calc_client(struct wnd *w)
{
    if (w == desktop)
        w->cr = w->wr;
    else
        client_for(w, &w->wr, NULL, NULL, NULL, &w->cr);
}

void nc_metrics(struct wnd *w, RECT *c)
{
    *c = w->wr;
    if (w == desktop)
        return;
    int b = border_w(w) + (w->exstyle & WS_EX_CLIENTEDGE ? 2 : 0) + (w->exstyle & WS_EX_STATICEDGE ? 1 : 0);
    c->left += b; c->right -= b; c->top += b; c->bottom -= b;
    if (has_caption(w))
        c->top += cap_h(w);
    c->top += menu_bar_height(w, w->wr.right - w->wr.left - 2 * border_w(w));
    if (w->style & WS_VSCROLL) c->right -= GetSystemMetrics(SM_CXVSCROLL);
    if (w->style & WS_HSCROLL) c->bottom -= GetSystemMetrics(SM_CYHSCROLL);
    if (c->right < c->left) c->right = c->left;
    if (c->bottom < c->top) c->bottom = c->top;
}

EXPORT BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD ex)
{
    struct wnd t;
    memset(&t, 0, sizeof t);
    t.style = style; t.exstyle = ex;
    rc_set(&t.wr, 0, 0, 1000, 1000);
    RECT c;
    nc_metrics(&t, &c);
    r->left -= c.left; r->top -= c.top; r->right += 1000 - c.right; r->bottom += 1000 - c.bottom;
    if (menu)
        r->top -= GetSystemMetrics(SM_CYMENU);
    return TRUE;
}
EXPORT BOOL WINAPI AdjustWindowRect(RECT *r, DWORD style, BOOL menu) { return AdjustWindowRectEx(r, style, menu, 0); }
