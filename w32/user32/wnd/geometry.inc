/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------------ geometry */

static int has_caption(struct wnd *w) { return (w->style & WS_CAPTION) == WS_CAPTION; }
static int cap_h(struct wnd *w) { return GetSystemMetrics(w->exstyle & WS_EX_TOOLWINDOW ? SM_CYSMCAPTION : SM_CYCAPTION); }

/* WS_EX_WINDOWEDGE is the system's to set, by the frame the window has: a
 * program that asks for it or takes it away is not heard (Windows 98 SE).
 * The static edge replaces it, but not in a new overlapped window. */
DWORD fix_exstyle(DWORD style, DWORD ex)
{
    int frame = (style & (WS_DLGFRAME | WS_THICKFRAME)) && !(ex & WS_EX_STATICEDGE);
    return (ex & WS_EX_DLGMODALFRAME) || frame ? ex | WS_EX_WINDOWEDGE : ex & ~WS_EX_WINDOWEDGE;
}

/* the frame, from the outside in: the raised or the static edge, the
 * sizing border, the border line */
static int border_w(struct wnd *w)
{
    int b = w->exstyle & WS_EX_WINDOWEDGE ? 2 : w->exstyle & WS_EX_STATICEDGE ? 1 : 0;
    if (w->iconic)                      /* a title and nothing else */
        return 3;
    if (w->style & WS_THICKFRAME)
        b += GetSystemMetrics(SM_CXFRAME) - 3;
    if ((w->style & (WS_BORDER | WS_DLGFRAME)) || (w->exstyle & WS_EX_DLGMODALFRAME))
        b++;
    return b;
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
    if (w->iconic) {
        c->right = c->left;
        c->bottom = c->top;
        return;
    }
    int b = border_w(w) + (w->exstyle & WS_EX_CLIENTEDGE ? 2 : 0);
    c->left += b; c->right -= b; c->top += b; c->bottom -= b;
    if (has_caption(w))
        c->top += cap_h(w);
    c->top += menu_bar_height(w, wr->right - wr->left - 2 * border_w(w));
    /* a scroll bar that does not fit is not there */
    if ((w->style & WS_VSCROLL) && c->right - c->left >= GetSystemMetrics(SM_CXVSCROLL))
        c->right -= GetSystemMetrics(SM_CXVSCROLL);
    if ((w->style & WS_HSCROLL) && c->bottom - c->top > GetSystemMetrics(SM_CYHSCROLL))
        c->bottom -= GetSystemMetrics(SM_CYHSCROLL);
    if (c->right < c->left) c->right = c->left;
    if (c->bottom < c->top) c->bottom = c->top;
}

/* The client area cr of w for its window rectangle wr, as the window's
 * procedure has it (WM_NCCALCSIZE: a program may take the frame for its
 * own, as Winamp does). old_wr/old_cr: where it is before a move or
 * resize: the message has wParam TRUE and coordinates of the parent's
 * client area. NULL: it is new; wParam FALSE and the screen's coordinates,
 * a child's too. A client area turned inside out is kept as it is. cr may
 * be &w->cr; returns 0, with cr untouched, when the window is gone. */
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
        rc_off(&c, dx, dy);
    } else {
        c = *wr;
        SendMessageA(h, WM_NCCALCSIZE, FALSE, (LPARAM)&c);
    }
    if (!W(h))
        return 0;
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
    if (w == desktop)
        *c = w->wr;
    else
        std_client(w, &w->wr, c);
}

/* the frame round a client area; scroll bars do not count */
EXPORT BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD ex)
{
    struct wnd t;
    memset(&t, 0, sizeof t);
    t.style = style;
    t.exstyle = fix_exstyle(style, ex);
    int b = border_w(&t) + (ex & WS_EX_CLIENTEDGE ? 2 : 0);
    InflateRect(r, b, b);
    if (has_caption(&t))
        r->top -= cap_h(&t);
    if (menu)
        r->top -= GetSystemMetrics(SM_CYMENU);
    return TRUE;
}
EXPORT BOOL WINAPI AdjustWindowRect(RECT *r, DWORD style, BOOL menu) { return AdjustWindowRectEx(r, style, menu, 0); }
