/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------------ geometry */

static int has_caption(struct wnd *w) { return (w->style & WS_CAPTION) == WS_CAPTION; }
static int cap_h(struct wnd *w) { return w->exstyle & WS_EX_TOOLWINDOW ? 14 : 18; }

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

/* w->cr for w->wr, as the window's procedure has it (WM_NCCALCSIZE: a
 * program may take the frame for its own, as Winamp does). old_wr/old_cr:
 * where it was before a move or resize (NULL: it is new or only its
 * style changed). Coordinates in the message are the parent's client
 * area's, ours are the screen's. */
void calc_client(struct wnd *w, const RECT *old_wr, const RECT *old_cr, WINDOWPOS *pos)
{
    if (w == desktop) {
        w->cr = w->wr;
        return;
    }
    int dx = w->parent ? w->parent->cr.left : 0, dy = w->parent ? w->parent->cr.top : 0;
    if (!w->proc || w->proc == DefWindowProcA) {
        std_client(w, &w->wr, &w->cr);
        return;
    }
    if (old_wr && old_cr) {
        NCCALCSIZE_PARAMS p;
        WINDOWPOS wp;
        memset(&wp, 0, sizeof wp);
        if (pos)
            wp = *pos;
        p.rgrc[0] = w->wr;
        p.rgrc[1] = *old_wr;
        p.rgrc[2] = *old_cr;
        for (int i = 0; i < 3; i++)
            rc_off(&p.rgrc[i], -dx, -dy);
        p.lppos = &wp;
        SendMessageA(w->h, WM_NCCALCSIZE, TRUE, (LPARAM)&p);
        if (!W(w->h))
            return;
        w->cr = p.rgrc[0];
    } else {
        RECT r = w->wr;
        rc_off(&r, -dx, -dy);
        SendMessageA(w->h, WM_NCCALCSIZE, FALSE, (LPARAM)&r);
        if (!W(w->h))
            return;
        w->cr = r;
    }
    rc_off(&w->cr, dx, dy);
    if (w->cr.right < w->cr.left) w->cr.right = w->cr.left;
    if (w->cr.bottom < w->cr.top) w->cr.bottom = w->cr.top;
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
    if (!(style & (WS_POPUP | WS_CHILD)))
        t.style |= WS_CAPTION;
    rc_set(&t.wr, 0, 0, 1000, 1000);
    RECT c;
    nc_metrics(&t, &c);
    r->left -= c.left; r->top -= c.top; r->right += 1000 - c.right; r->bottom += 1000 - c.bottom;
    if (menu)
        r->top -= GetSystemMetrics(SM_CYMENU);
    return TRUE;
}
EXPORT BOOL WINAPI AdjustWindowRect(RECT *r, DWORD style, BOOL menu) { return AdjustWindowRectEx(r, style, menu, 0); }
