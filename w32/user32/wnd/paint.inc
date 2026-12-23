/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

int visible_chain(struct wnd *w)
{
    if (!ISVIS(w))
        return 0;
    while ((w = w->parent) != NULL)     /* in a minimized window nothing shows */
        if (!ISVIS(w) || w->iconic)
            return 0;
    return 1;
}

static void erase_now_x(struct wnd *w, int kids);       /* position.inc */

/* cut out of the windows under it and of a WS_CLIPCHILDREN parent: not
 * with WS_EX_TRANSPARENT, whose window draws on what they painted (Age of
 * Empires' setup has buttons without a picture of their own) */
static int covers(struct wnd *w) { return ISVIS(w) && !(w->exstyle & WS_EX_TRANSPARENT); }

/* clipped first: what lies outside the clip then costs a comparison,
 * not a region to cut */
void vis_region(struct wnd *w, int client, const RECT *clip, struct rl *out)
{
    rl_set(out, client ? &w->cr : &w->wr);
    if (clip)
        rl_and(out, clip);
    if (!visible_chain(w)) {
        out->n = 0;
        return;
    }
    for (struct wnd *p = w->parent; p; p = p->parent)
        rl_and(out, &p->cr);
    /* siblings above cut a window out when it has WS_CLIPSIBLINGS (top-level
     * windows always do); other children overlap, as in Windows: a group
     * box does not hide the buttons inside it */
    for (struct wnd *x = w; x->parent; x = x->parent)
        if (x->parent == desktop || (x->style & WS_CLIPSIBLINGS))
            for (struct wnd *s = x->parent->child; s && s != x; s = s->next)
                if (covers(s))
                    rl_sub(out, &s->wr);
    if (client && (w == desktop || (w->style & WS_CLIPCHILDREN)))
        for (struct wnd *c = w->child; c; c = c->next)
            if (covers(c))
                rl_sub(out, &c->wr);
}

/* a DC for drawing on w; clip in screen coordinates */
HDC dc_for(struct wnd *w, int client, const RECT *clip)
{
    HDC dc;
    if (client && w->owndc) {
        dc = w->owndc;
    } else {
        dc = gdi_screen_dc(w->h);
        if (client && (w->cls->wc.style & CS_OWNDC))
            w->owndc = dc;
    }
    struct rl v;
    vis_region(w, client, clip, &v);
    RECT *o = client ? &w->cr : &w->wr;
    gdi_set_vis(dc, o->left, o->top, v.r, v.n);
    if (gdi_track_vis)
        gdi_track_vis(dc, client, clip);
    return dc;
}

/* GDI32: is h the foreground window or inside it (RealizePalette) */
static BOOL WINAPI in_foreground(HWND h)
{
    struct wnd *w = W(h);
    if (!w || !active_w)
        return TRUE;
    while (ISCHILD(w) && w->parent)
        w = w->parent;
    return w == active_w || w == desktop;
}

/* GDI32 asks again for a window DC's visible part (W98RW_GdiVisHook) */
static void WINAPI vis_refresh(HDC dc, HWND h, int client, const RECT *clip)
{
    struct wnd *w = h ? W(h) : NULL;
    if (!w) {
        gdi_set_vis(dc, 0, 0, NULL, 0);
        return;
    }
    struct rl v;
    vis_region(w, client, clip, &v);
    RECT *o = client ? &w->cr : &w->wr;
    gdi_set_vis(dc, o->left, o->top, v.r, v.n);
}

/* ------------------------------------------------------------ painting */

void invalidate(struct wnd *w, const RECT *cl, int erase, int children)
{
    RECT all;
    rc_set(&all, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    RECT r = all;
    if (cl && !rc_and(&r, cl, &all))
        return;
    rc_union(&w->upd, &w->upd, &r);
    w->upd_erase |= erase;
    wake(w->tid);                   /* it has painting to do */
    qs_mark(w->tid, QS_PAINT);
    if (!children && (w->style & WS_CLIPCHILDREN))
        return;
    RECT scr = r;
    rc_off(&scr, w->cr.left, w->cr.top);
    for (struct wnd *c = w->child; c; c = c->next) {
        RECT x;
        if (ISVIS(c) && rc_and(&x, &scr, &c->wr)) {
            RECT cx;
            if (rc_and(&cx, &x, &c->cr)) {
                rc_off(&cx, -c->cr.left, -c->cr.top);
                invalidate(c, &cx, erase, children);
            }
            if (x.left < c->cr.left || x.top < c->cr.top || x.right > c->cr.right || x.bottom > c->cr.bottom)
                c->need_nc = 1;
        }
    }
}

/* w itself, without its children, has to repaint what of r is its own */
static int expose_self(struct wnd *w, const RECT *r)
{
    if (!ISVIS(w))
        return 0;
    RECT x;
    if (!rc_and(&x, r, &w->wr))
        return 0;
    if (x.left < w->cr.left || x.top < w->cr.top || x.right > w->cr.right || x.bottom > w->cr.bottom)
        w->need_nc = 1;
    RECT c;
    if (rc_and(&c, &x, &w->cr)) {
        rc_off(&c, -w->cr.left, -w->cr.top);
        RECT all;
        rc_set(&all, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
        rc_and(&c, &c, &all);
        rc_union(&w->upd, &w->upd, &c);
        w->upd_erase = 1;
    }
    return 1;
}

static void expose_w(struct wnd *w, const RECT *r)
{
    if (!expose_self(w, r) || w->iconic)
        return;
    for (struct wnd *ch = w->child; ch; ch = ch->next)
        expose_w(ch, r);
}

void expose(const RECT *r)
{
    wake(0);                        /* whoever has windows there paints */
    if (desktop)
        expose_w(desktop, r);
}

/* w no longer covers r (it moved, shrank or was hidden): its parent and the
 * windows under it repaint there. The windows above it never showed
 * through, so they are left alone: closing a window does not repaint the
 * taskbar. all: w also changed its place in the Z order, so any of its
 * siblings may have been under it. */
static void expose_under(struct wnd *w, const RECT *r, int all)
{
    struct wnd *p = w->parent;
    if (!p) {
        expose(r);
        return;
    }
    wake(0);
    for (struct wnd *a = p; a; a = a->parent)       /* a hidden parent shows nothing */
        if (!ISVIS(a) || a->iconic)
            return;
    expose_self(p, r);
    for (struct wnd *s = all ? p->child : w->next; s; s = s->next)
        if (s != w)
            expose_w(s, r);
}

/* a window of this process (or the desktop) that needs painting */
static struct wnd *pending_in(struct wnd *w, DWORD me)
{
    if (!ISVIS(w) || PARKED(w))
        return NULL;
    if ((w->need_nc || !rc_empty(&w->upd)) && (w->tid == me || !w->tid))
        return w;
    if (w->iconic)
        return NULL;
    /* a transparent window paints after its siblings, over them */
    for (int see = 0, any = 1; see < 2 && any; see++) {
        any = 0;
        for (struct wnd *c = w->child; c; c = c->next) {
            int t = (c->exstyle & WS_EX_TRANSPARENT) != 0;
            any |= t;
            struct wnd *p = t == see ? pending_in(c, me) : NULL;
            if (p)
                return p;
        }
    }
    return NULL;
}

struct wnd *paint_pending(struct wnd *from)
{
    /* A DOS VM has the whole screen: what would be painted is not seen,
     * and all of it is painted again when the screen comes back
     * (W98RW_UserScreenRestored). Windows 98 does not paint then either. */
    if (dos_screen)
        return NULL;
    return pending_in(from ? from : desktop, MET());
}

EXPORT BOOL WINAPI InvalidateRect(HWND h, const RECT *r, BOOL erase)
{
    if (!h) {
        RECT s;
        rc_set(&s, 0, 0, scr_w, scr_h);
        expose(&s);
        return TRUE;
    }
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    invalidate(w, r, erase, 0);
    return TRUE;
}

EXPORT BOOL WINAPI InvalidateRgn(HWND h, HRGN rgn, BOOL erase)
{
    if (!rgn)
        return InvalidateRect(h, NULL, erase);
    RECT box;
    GetRgnBox(rgn, &box);
    return InvalidateRect(h, &box, erase);
}

EXPORT BOOL WINAPI ValidateRect(HWND h, const RECT *r)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    RECT *u = &w->upd;
    int across = !r || (r->left <= u->left && r->right >= u->right), down = !r || (r->top <= u->top && r->bottom >= u->bottom);
    if (across && down) {
        rc_set(u, 0, 0, 0, 0);
        w->upd_erase = 0;
    } else if (across) {            /* what is left has to be a rectangle: one side goes */
        if (r->top <= u->top)
            u->top = imax(u->top, r->bottom);
        else if (r->bottom >= u->bottom)
            u->bottom = imin(u->bottom, r->top);
    } else if (down) {
        if (r->left <= u->left)
            u->left = imax(u->left, r->right);
        else if (r->right >= u->right)
            u->right = imin(u->right, r->left);
    }
    return TRUE;
}
EXPORT BOOL WINAPI ValidateRgn(HWND h, HRGN r) { return ValidateRect(h, NULL); }

EXPORT BOOL WINAPI GetUpdateRect(HWND h, RECT *r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (r)
        *r = w->upd;
    return !rc_empty(&w->upd);
}

EXPORT int WINAPI GetUpdateRgn(HWND h, HRGN r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return ERROR;
    SetRectRgn(r, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return rc_empty(&w->upd) ? NULLREGION : SIMPLEREGION;
}

/* keeps drawing on dc out of the window's update region (in the client
 * coordinates GetDC gives) */
EXPORT int WINAPI ExcludeUpdateRgn(HDC dc, HWND h)
{
    struct wnd *w = W(h);
    RECT r;
    if (!w || !dc)
        return ERROR;
    if (!rc_empty(&w->upd))
        return ExcludeClipRect(dc, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return GetClipBox(dc, &r);
}

EXPORT HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (!w || !ps)
        return NULL;
    if (w->need_nc)
        nc_paint(w);
    RECT u = w->upd, scr = u;
    rc_off(&scr, w->cr.left, w->cr.top);
    int erase = w->upd_erase;
    rc_set(&w->upd, 0, 0, 0, 0);
    w->upd_erase = 0;
    /* without WS_CLIPCHILDREN the parent paints over its children: they
     * paint again afterwards, even if they already did (UpdateWindow) */
    if (!(w->style & WS_CLIPCHILDREN) && w != desktop && !rc_empty(&u))
        for (struct wnd *c = w->child; c; c = c->next) {
            RECT x, cx;
            if (ISVIS(c) && rc_and(&x, &scr, &c->wr)) {
                if (rc_and(&cx, &x, &c->cr)) {
                    rc_off(&cx, -c->cr.left, -c->cr.top);
                    invalidate(c, &cx, 1, 1);
                }
                if (x.left < c->cr.left || x.top < c->cr.top || x.right > c->cr.right || x.bottom > c->cr.bottom)
                    c->need_nc = 1;
            }
        }
    caret_hide_for_paint(w);
    HDC dc = dc_for(w, 1, &scr);
    if (w->owndc == dc)
        gdi_reset_dc(dc) , dc_for(w, 1, &scr);
    gdi_cursor(mouse_x, mouse_y, 0);
    memset(ps, 0, sizeof *ps);
    ps->hdc = dc;
    ps->rcPaint = u;
    if (erase) {
        int bare = !SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
        if (!(w = W(h)))
            return dc;
        w->bare = bare;
    }
    ps->fErase = w->bare;
    w->painting++;
    return dc;
}

EXPORT BOOL WINAPI EndPaint(HWND h, const PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (w && w->painting)
        w->painting--;
    if (ps && ps->hdc && (!w || ps->hdc != w->owndc))
        DeleteDC(ps->hdc);
    if (w)
        caret_show_after_paint(w);
    return TRUE;
}

EXPORT HDC WINAPI GetDCEx(HWND h, HRGN clip, DWORD flags)
{
    wnd_init();
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return NULL;
    HDC dc;
    if (!h) {
        /* GetDC(NULL): the whole screen, over every window */
        dc = gdi_screen_dc(desktop->h);
        gdi_set_vis(dc, 0, 0, &desktop->wr, 1);
    } else
        dc = dc_for(w, !(flags & DCX_WINDOW), NULL);
    if (w->owndc != dc)
        gdi_reset_dc(dc);
    if (clip && (flags & (DCX_INTERSECTRGN | DCX_EXCLUDERGN)))
        ExtSelectClipRgn(dc, clip, flags & DCX_EXCLUDERGN ? RGN_DIFF : RGN_AND);
    gdi_cursor(mouse_x, mouse_y, 0);
    return dc;
}
EXPORT HDC WINAPI GetDC(HWND h) { return GetDCEx(h, NULL, 0); }
EXPORT HDC WINAPI GetWindowDC(HWND h) { return GetDCEx(h, NULL, DCX_WINDOW); }

EXPORT int WINAPI ReleaseDC(HWND h, HDC dc)
{
    struct wnd *w = W(gdi_dc_window(dc));
    if (w && w->owndc == dc)
        return 1;
    return DeleteDC(dc);
}

static BOOL update_one(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (w->need_nc)
        nc_paint(w);
    if (!rc_empty(&w->upd) && visible_chain(w))
        SendMessageA(h, WM_PAINT, 0, 0);
    return TRUE;
}

static void update_tree(struct wnd *w)
{
    HWND h = w->h, ch;
    update_one(h);
    for (struct wnd *c = W(h) ? w->child : NULL; c; c = W(ch) ? c->next : NULL) {
        ch = c->h;
        update_tree(c);
    }
}

/* the child windows too, as on Windows 98 SE */
EXPORT BOOL WINAPI UpdateWindow(HWND h)
{
    struct wnd *w = W(h);
    if (w)
        update_tree(w);
    return w != NULL;
}

EXPORT BOOL WINAPI RedrawWindow(HWND h, const RECT *r, HRGN rgn, UINT f)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return FALSE;
    RECT box, *pr = (RECT *)r;
    if (rgn) { GetRgnBox(rgn, &box); pr = &box; }
    if (f & RDW_INVALIDATE)
        invalidate(w, pr, (f & RDW_ERASE) != 0, (f & RDW_ALLCHILDREN) != 0);
    if (f & RDW_FRAME)
        w->need_nc = 1;
    if (f & RDW_VALIDATE)
        ValidateRect(w->h, pr);
    if (f & RDW_UPDATENOW) {
        if (f & RDW_ALLCHILDREN) update_tree(w);
        else update_one(w->h);
    } else if (f & RDW_ERASENOW) {
        erase_now_x(w, !(f & RDW_NOCHILDREN));  /* the frame and the background, not WM_PAINT */
    }
    return TRUE;
}

/* One window at a time may be locked. We do not hold back its drawing
 * while it is locked; unlocking repaints it with all its children, as on
 * Windows 98: Half-Life locks its menu while it changes the page, then
 * invalidates only the menu window, which clips its children, and counts
 * on the unlock to repaint the new page's buttons. */
static HWND locked_wnd;

EXPORT BOOL WINAPI LockWindowUpdate(HWND h)
{
    if (locked_wnd && !IsWindow(locked_wnd))
        locked_wnd = NULL;
    if (h) {
        if (locked_wnd || !W(h))
            return FALSE;
        locked_wnd = h;
        return TRUE;
    }
    HWND was = locked_wnd;
    locked_wnd = NULL;
    if (was)
        RedrawWindow(was, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    return TRUE;
}

EXPORT BOOL WINAPI ScrollWindowEx(HWND h, int dx, int dy, const RECT *scroll, const RECT *clip, HRGN upd, RECT *ur, UINT f)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    RECT r;
    rc_set(&r, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    if (scroll) rc_and(&r, &r, scroll);
    if (clip) rc_and(&r, &r, clip);
    /* move what is on the screen, then repaint the uncovered strips (the
     * visible region keeps covered parts out of the copy) */
    HDC dc = GetDC(h);
    BitBlt(dc, r.left + dx, r.top + dy, r.right - r.left, r.bottom - r.top, dc, r.left, r.top, SRCCOPY);
    ReleaseDC(h, dc);
    RECT a;
    if (dx > 0) { a = r; a.right = a.left + dx; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dx < 0) { a = r; a.left = a.right + dx; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dy > 0) { a = r; a.bottom = a.top + dy; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dy < 0) { a = r; a.top = a.bottom + dy; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    /* parts that were covered by other windows have no pixels to move */
    struct rl v;
    vis_region(w, 1, NULL, &v);
    RECT box;
    rl_box(&v, &box);
    if (v.n != 1)
        invalidate(w, &r, (f & SW_ERASE) != 0, 0);
    if (f & SW_SCROLLCHILDREN)
        for (struct wnd *c = w->child; c; c = c->next) {
            rc_off(&c->wr, dx, dy);
            rc_off(&c->cr, dx, dy);
        }
    if (ur)
        *ur = w->upd;
    if (upd)
        SetRectRgn(upd, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return TRUE;
}

EXPORT BOOL WINAPI ScrollWindow(HWND h, int dx, int dy, const RECT *r, const RECT *c)
{
    return ScrollWindowEx(h, dx, dy, r, c, NULL, NULL, SW_INVALIDATE | SW_ERASE | (r ? 0 : SW_SCROLLCHILDREN));
}

/* Only what is inside the clip rectangle and can be seen moves. Of that
 * area and the one it moves to, what gets no such pixels is to be painted,
 * and keeps what it had: also where another window covers the source. The
 * regions are in device coordinates. As Windows 98 SE does it
 * (docs/testing/gd5429.md, "ScrollDC"). */
EXPORT BOOL WINAPI ScrollDC(HDC dc, int dx, int dy, const RECT *r, const RECT *c, HRGN upd, RECT *ur)
{
    RECT box, from, to, lim;
    int kind = GetClipBox(dc, &box);
    if (kind == ERROR)
        return FALSE;
    lim = box;
    if (c)
        rc_and(&lim, &lim, c);
    from = lim;
    if (r)
        rc_and(&from, &from, r);
    rc_set(&to, from.left + dx, from.top + dy, from.right + dx, from.bottom + dy);
    int some = rc_and(&to, &to, &lim);
    HRGN want = NULL, got = NULL;
    if (upd || ur || kind != SIMPLEREGION) {
        POINT p[2] = { { 0, 0 }, { dx, dy } };
        RECT d[2] = { from, to };
        LPtoDP(dc, p, 2);
        LPtoDP(dc, (POINT *)d, 4);
        HRGN seen = CreateRectRgn(0, 0, 0, 0), app = CreateRectRgn(0, 0, 0, 0);
        want = CreateRectRgnIndirect(&d[0]);
        got = CreateRectRgnIndirect(&d[1]);
        GetRandomRgn(dc, seen, 4);
        if (GetClipRgn(dc, app) == 1)
            CombineRgn(seen, seen, app, RGN_AND);
        CombineRgn(want, want, got, RGN_OR);
        CombineRgn(want, want, seen, RGN_AND);
        OffsetRgn(seen, p[1].x - p[0].x, p[1].y - p[0].y);
        CombineRgn(got, got, seen, RGN_AND);
        CombineRgn(want, want, got, RGN_DIFF);
        DeleteObject(seen);
        DeleteObject(app);
    }
    if (some) {
        int saved = kind == SIMPLEREGION ? 0 : SaveDC(dc);
        if (saved)
            ExtSelectClipRgn(dc, got, RGN_AND);
        BitBlt(dc, to.left, to.top, to.right - to.left, to.bottom - to.top, dc, to.left - dx, to.top - dy, SRCCOPY);
        if (saved)
            RestoreDC(dc, saved);
    }
    if (ur) {
        GetRgnBox(want, ur);
        DPtoLP(dc, (POINT *)ur, 2);
    }
    if (upd)
        CombineRgn(upd, want, NULL, RGN_COPY);
    if (want) {
        DeleteObject(want);
        DeleteObject(got);
    }
    return TRUE;
}
