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

#define DCX_USESTYLE 0x10000            /* GetDC: as the class and the window say */

/* the parts of a window: all of it, its client area, or (CS_PARENTDC,
 * DCX_PARENTCLIP) its client area with drawing in all of its parent's */
enum {
    WHOLE_WINDOW, CLIENT_AREA, PARENT_AREA, PART = 3,
    OVER_SIBLINGS = 4, OVER_CHILDREN = 8        /* it draws over them, whatever the styles say */
};

/* clipped first: what lies outside the clip then costs a comparison,
 * not a region to cut. in: only what is in this list; it may be out itself. */
static void vis_region_in(struct wnd *w, int part, const RECT *clip, const struct rl *in, struct rl *out)
{
    int over = part & ~PART;
    part &= PART;
    struct wnd *up = part == PARENT_AREA && w->parent ? w->parent : w;
    if (in) {
        if (in != out)
            rl_copy(out, in);
        rl_and(out, part ? &up->cr : &w->wr);
    } else
        rl_set(out, part ? &up->cr : &w->wr);
    if (clip)
        rl_and(out, clip);
    if (!visible_chain(w)) {
        out->n = 0;
        return;
    }
    for (struct wnd *p = up->parent; p; p = p->parent)
        rl_and(out, &p->cr);
    /* siblings above cut a window out when it has WS_CLIPSIBLINGS (top-level
     * windows always do); other children overlap, as in Windows: a group
     * box does not hide the buttons inside it */
    for (struct wnd *x = up; x->parent; x = x->parent)
        if ((x->parent == desktop || (x->style & WS_CLIPSIBLINGS)) && !(x == w && (over & OVER_SIBLINGS)))
            for (struct wnd *s = x->parent->child; s && s != x; s = s->next)
                if (covers(s))
                    rl_sub(out, &s->wr);
    if (part == CLIENT_AREA && !(over & OVER_CHILDREN) && (w == desktop || (w->style & WS_CLIPCHILDREN)))
        for (struct wnd *c = w->child; c; c = c->next)
            if (covers(c))
                rl_sub(out, &c->wr);
}

void vis_region(struct wnd *w, int part, const RECT *clip, struct rl *out) { vis_region_in(w, part, clip, NULL, out); }

/* GetDC and BeginPaint: a class with CS_PARENTDC lets its child windows
 * draw outside, unless the window has WS_CLIPSIBLINGS. Our own controls
 * rely on being clipped, except combo boxes and list boxes (OUTSIDE). */
static int client_part(struct wnd *w)
{
    return (w->cls->wc.style & CS_PARENTDC) && w->cls->builtin != 1 && ISCHILD(w) && !(w->style & WS_CLIPSIBLINGS) ? PARENT_AREA : CLIENT_AREA;
}

static int vis_rough;                   /* the last dc_for had too few rectangles for it */

/* where w's own DC or its class's is kept; NULL: it has none */
static struct own_dc *own_of(struct wnd *w)
{
    UINT style = w->cls->wc.style;
    return w->own.dc || (style & CS_OWNDC) ? &w->own : style & CS_CLASSDC ? &w->cls->own : NULL;
}

static int is_own(struct wnd *w, HDC dc)
{
    struct own_dc *own = w ? own_of(w) : NULL;
    return own && own->dc == dc;
}

/* dc draws on this part of w from now on; clip in screen coordinates. in
 * (or NULL): only inside these rectangles, which clip encloses; they become
 * what is visible. */
static HDC dc_on(HDC dc, struct wnd *w, int part, const RECT *clip, struct rl *in)
{
    struct rl all, *v = in ? in : &all;
    unsigned lost = rl_lost;
    vis_region_in(w, part, clip, in, v);
    vis_rough = lost != rl_lost;
    RECT *o = part & PART ? &w->cr : &w->wr;
    if (gdi_track_vis)
        gdi_track_vis(dc, w->h, part, clip);
    gdi_set_vis(dc, o->left, o->top, v->r, v->n);
    return dc;
}

/* a DC of its own for this once, also when the window keeps one: DeleteDC */
HDC dc_cache_for(struct wnd *w, int part)
{
    HDC dc = dc_on(gdi_screen_dc(w->h), w, part, NULL, NULL);
    if (part == WHOLE_WINDOW && w->nc_only && w->tid == GetCurrentThreadId() && gdi_vis_part)
        gdi_vis_part(dc, w->nc_only->r, w->nc_only->n);
    return dc;
}

/* the DC GetDC or BeginPaint gives for w */
static HDC dc_for(struct wnd *w, const RECT *clip, struct rl *in)
{
    struct own_dc *own = own_of(w);
    HDC dc = own && own->dc ? own->dc : gdi_screen_dc(w->h);
    if (own) {
        if (!own->dc)                   /* it goes with the window or the class */
            gdi_hold_dc(own->dc = gdi_share(dc), 1);
        own->h = w->h;
    }
    return dc_on(dc, w, client_part(w), clip, in);
}

/* GetDCEx's region (screen coordinates): dc draws only in it, or outside */
static void dc_region(HDC dc, HRGN rgn, int outside)
{
    struct rl l, all;
    l.n = gdi_rgn_rects(rgn, l.r, RL_MAX);
    if (l.n < 0 || l.n > RL_MAX || !gdi_vis_part)
        return;
    if (outside) {
        rl_set(&all, &desktop->wr);
        for (int i = 0; i < l.n; i++)
            rl_sub(&all, &l.r[i]);
        rl_copy(&l, &all);
    }
    gdi_vis_part(dc, l.r, l.n);
}

/* a DC to paint w's update region: only that is visible in it. Its own DC
 * comes with the attributes it has. */
static HDC dc_for_update(struct wnd *w)
{
    const RECT *clip = NULL, *r = upd_rects(w);
    int n = w->upd.n;
    struct rl l, v, *in = NULL;
    RECT none = { 0, 0, 0, 0 }, box;
    if (n > 1) {
        upd_get(w, &l);
        if (client_part(w) == CLIENT_AREA) {
            rl_and(&l, &w->cr);
            if (l.n <= 8)               /* one rectangle is a simple region, and drawn faster */
                rl_merge(&l, 0);
            n = l.n;
            in = &v;                    /* few children lie in it */
            rl_copy(&v, &l);
        }
        r = l.r;
        rl_box(&l, &box);
        clip = &box;
    } else if (!n)
        clip = &none;
    else if (n == 1 && !w->upd.whole)
        clip = r;
    HDC dc = dc_for(w, clip, in);
    if (n > 1 && gdi_vis_part)
        gdi_vis_part(dc, r, n);
    /* More children than a list of rectangles can cut out: what is drawn
     * here goes over some of them, so they are drawn again after it. */
    if (vis_rough && (w->style & WS_CLIPCHILDREN) && w != desktop) {
        struct rl over;
        if (in)
            rl_copy(&over, in);
        else
            rl_set(&over, clip ? clip : &w->cr);
        for (struct wnd *c = w->child; c; c = c->next)
            if (ISVIS(c)) {
                l.n = 0;
                for (int i = 0; i < over.n; i++)
                    if (rc_meet(&over.r[i], &c->wr))
                        rc_and(&l.r[l.n++], &over.r[i], &c->wr);
                if (l.n)
                    inv_in(c, &l, INV_ERASE | INV_NC | INV_ALL);
            }
    }
    gdi_cursor(mouse_x, mouse_y, 0);
    gdi_hold_dc(dc, 1);
    return dc;
}

/* and back: its own DC shows all of the window again */
static void update_dc_done(struct wnd *w, HDC dc)
{
    struct own_dc *own = w ? own_of(w) : NULL;
    if (!own || own->dc != dc)
        gdi_hold_dc(dc, 0);
    else if (own->h == w->h) {
        dc_for(w, NULL, NULL);
        if (own->rgn)
            dc_region(dc, own->rgn, own->outside);
    }
}

/* GDI32: is h the foreground window or inside it (RealizePalette)? The
 * screen's own DC is not, so nothing it realizes reaches the hardware
 * palette while a window is active (PALPROBE /W on Windows 98 SE) */
static BOOL WINAPI in_foreground(HWND h)
{
    struct wnd *w = W(h);
    if (!w || !active_w)
        return TRUE;
    return root_of(w) == active_w;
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
    RECT *o = client & PART ? &w->cr : &w->wr;
    gdi_set_vis(dc, o->left, o->top, v.r, v.n);
}

/* ------------------------------------------------------------ painting */

/* a window of this process (or the desktop) that needs painting */
static struct wnd *pending_in(struct wnd *w, DWORD me)
{
    if (!ISVIS(w) || PARKED(w))
        return NULL;
    if ((w->need_nc == NC_NOW || upd_pending(w)) && (w->tid == me || !w->tid))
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

static BOOL inv_window(HWND h, const RECT *r, HRGN rgn, int f)
{
    struct wnd *w = W(h);
    struct rl l;
    if (w && visible_chain(w) && inv_region(w, r, rgn, 0, &l))
        inv_in(w, &l, f);
    return w != NULL;
}

EXPORT BOOL WINAPI InvalidateRect(HWND h, const RECT *r, BOOL erase)
{
    if (!h)                             /* all of the screen, whatever r says, and it is erased at once */
        return RedrawWindow(NULL, NULL, NULL, RDW_WHOLE | RDW_ERASENOW);
    return inv_window(h, r, NULL, erase ? INV_ERASE : 0);
}

EXPORT BOOL WINAPI InvalidateRgn(HWND h, HRGN rgn, BOOL erase)
{
    return inv_window(h, NULL, rgn, erase ? INV_ERASE : 0);
}

static BOOL val_window(struct wnd *w, const RECT *r, HRGN rgn, int f)
{
    struct rl l;
    if (!w)
        return FALSE;
    if (!r && !rgn)
        validate(w, NULL, f, 1);
    else if (inv_region(w, r, rgn, 0, &l))
        validate(w, &l, f, 1);
    return TRUE;
}

EXPORT BOOL WINAPI ValidateRect(HWND h, const RECT *r) { return val_window(W(h), r, NULL, 0); }
EXPORT BOOL WINAPI ValidateRgn(HWND h, HRGN rgn) { return val_window(W(h), NULL, rgn, 0); }

static void erase_now(struct wnd *w, int all);

EXPORT BOOL WINAPI GetUpdateRect(HWND h, RECT *r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (erase && w->upd.n)
        erase_now(w, 0);
    if (!(w = W(h)))
        return FALSE;
    if (r)
        upd_client(w, NULL, r);
    if (r && !w->upd.n)
        rc_set(r, 0, 0, 0, 0);
    return w->upd.n != 0;
}

EXPORT int WINAPI GetUpdateRgn(HWND h, HRGN r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return ERROR;
    if (erase && w->upd.n)
        erase_now(w, 0);
    if (!(w = W(h)))
        return ERROR;
    struct rl l;
    upd_client(w, &l, NULL);
    return rl_to_rgn(&l, r);
}

/* keeps drawing on dc out of the window's update region (in the client
 * coordinates GetDC gives) */
EXPORT int WINAPI ExcludeUpdateRgn(HDC dc, HWND h)
{
    struct wnd *w = W(h);
    RECT r;
    if (!w || !dc)
        return ERROR;
    int kind = GetClipBox(dc, &r);
    struct rl l;
    upd_client(w, &l, NULL);
    for (int i = 0; i < l.n; i++)
        kind = ExcludeClipRect(dc, l.r[i].left, l.r[i].top, l.r[i].right, l.r[i].bottom);
    return kind;
}

/* the frame, as far as the update region goes */
static void nc_paint_update(struct wnd *w)
{
    HRGN part = NULL;
    if (w->upd.n && !w->upd.whole && nc_hears(w)) {
        struct rl l;
        upd_get(w, &l);
        part = CreateRectRgn(0, 0, 0, 0);
        rl_to_rgn(&l, part);
    }
    HWND h = w->h;
    HRGN was = w->nc_rgn;
    w->nc_rgn = part;
    nc_send(w, part);
    if ((w = W(h)) != NULL)
        w->nc_rgn = was;
    if (part)
        DeleteObject(part);
}

/* WM_ERASEBKGND with a DC for the update region. The window may be gone. */
static HDC erase_update(HWND h, struct wnd *w)
{
    HDC dc = dc_for_update(w);
    w->upd_erase = 0;
    int kept = !SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
    if ((w = W(h)) != NULL)
        w->upd_kept = kept;
    return dc;
}

EXPORT HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    if (w->need_nc)
        nc_paint_update(w);
    if (!(w = W(h)))
        return NULL;
    w->need_nc = 0;                     /* asked for again while it was drawn: once is enough */
    caret_hide_for_paint(w);
    HDC dc = dc_for_update(w);
    int erase = w->upd_erase;
    upd_clear(w);
    w->upd.internal = 0;
    w->upd_erase = 0;
    /* On SE a null structure still consumes the update and returns a
     * DC, but the client receives no erase request. */
    if (!ps) {
        if (w->paint_dc)
            update_dc_done(w, w->paint_dc);
        else
            w->painting++;
        w->paint_dc = dc;
        return dc;
    }
    memset(ps, 0, sizeof *ps);
    ps->hdc = dc;
    RECT all;
    rc_set(&all, 0, 0, rc_w(&w->cr), rc_h(&w->cr));
    if (GetClipBox(dc, &ps->rcPaint) == NULLREGION || !rc_and(&ps->rcPaint, &ps->rcPaint, &all))
        rc_set(&ps->rcPaint, 0, 0, 0, 0);
    else if (erase)
        w->upd_kept = !SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
    if (!(w = W(h)))
        return dc;
    ps->fErase = w->upd_kept;           /* until a WM_ERASEBKGND is answered, also when none is due */
    w->painting++;
    return dc;
}

EXPORT BOOL WINAPI EndPaint(HWND h, const PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (w && w->painting)
        w->painting--;
    HDC dc = ps ? ps->hdc : w ? w->paint_dc : NULL;
    if (w && dc == w->paint_dc)
        w->paint_dc = NULL;
    if (dc)
        update_dc_done(w, dc);
    if (w)
        caret_show_after_paint(w);
    return TRUE;
}

/* GetDCEx's region belongs to the DC: it goes with ReleaseDC, or with
 * the next region for a window's own DC (Windows 98 SE) */
static struct { HDC dc; HRGN rgn; DWORD pid; } kept_rgn[16];

static void dc_keeps(HDC dc, HRGN rgn)
{
    for (int i = 0; i < 16; i++)
        if (!kept_rgn[i].dc) {
            kept_rgn[i].dc = dc;
            kept_rgn[i].rgn = rgn;
            kept_rgn[i].pid = ME();
            return;
        }
}

/* process pid ended: GDI32 deletes its DCs and regions */
PROCESS_END static void dc_regions_end(DWORD pid)
{
    for (int i = 0; i < 16; i++)
        if (kept_rgn[i].pid == pid)
            kept_rgn[i].dc = NULL;
}

static void dc_leaves(HDC dc)
{
    RECT r;
    for (int i = 0; i < 16; i++)
        if (kept_rgn[i].dc == dc) {
            kept_rgn[i].dc = NULL;
            if (gdi_rgn_rects(kept_rgn[i].rgn, &r, 0) >= 0)
                DeleteObject(kept_rgn[i].rgn);
        }
}

/* Without DCX_CACHE, DCX_USESTYLE or DCX_PARENTCLIP it is the window's own
 * DC or none, whatever other flags there are: a program that asks for
 * DCX_WINDOW | DCX_INTERSECTRGN alone gets NULL on Windows 98 SE too. */
EXPORT HDC WINAPI GetDCEx(HWND h, HRGN clip, DWORD flags)
{
    wnd_init();
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return NULL;
    struct own_dc *own = h && !(flags & (DCX_CACHE | DCX_WINDOW | DCX_PARENTCLIP)) ? own_of(w) : NULL;
    int over = flags & DCX_USESTYLE ? 0 : (flags & DCX_CLIPSIBLINGS ? 0 : OVER_SIBLINGS) | (flags & DCX_CLIPCHILDREN ? 0 : OVER_CHILDREN);
    int part = flags & DCX_WINDOW ? WHOLE_WINDOW | over : flags & DCX_USESTYLE ? client_part(w) :
               !(flags & DCX_PARENTCLIP) ? CLIENT_AREA | over : flags & DCX_CLIPSIBLINGS ? CLIENT_AREA | over : PARENT_AREA;
    if (clip == (HRGN)1 || !(flags & (DCX_INTERSECTRGN | DCX_EXCLUDERGN)))
        clip = NULL;                    /* WM_NCPAINT's 1: all of the window */
    HDC dc;
    if (h && !own_of(w) && !(flags & (DCX_CACHE | DCX_USESTYLE | DCX_PARENTCLIP)))
        return NULL;
    if (own) {
        int other = own->h != h;
        if (other || (flags & (DCX_INTERSECTRGN | DCX_EXCLUDERGN))) {
            if (own->rgn && !other)
                DeleteObject(own->rgn);
            own->rgn = gdi_share(clip);
            if (clip && clip == w->nc_rgn) {    /* which nc_paint_update deletes */
                own->rgn = gdi_share(CreateRectRgn(0, 0, 0, 0));
                CombineRgn(own->rgn, clip, NULL, RGN_COPY);
            }
            own->outside = (flags & DCX_EXCLUDERGN) != 0;
        }
        if (own->dc && !other && w->painting && !clip)
            dc = own->dc;               /* as BeginPaint left it */
        else
            dc = dc_for(w, NULL, NULL);
        clip = own->rgn;
    } else {
        if (!h) {
            /* GetDC(NULL): the whole screen, over every window */
            dc = gdi_screen_dc(desktop->h);
            gdi_set_vis(dc, 0, 0, &desktop->wr, 1);
        } else
            dc = dc_cache_for(w, part);
        gdi_reset_dc(dc);
        if (clip && clip != w->nc_rgn)      /* that one nc_paint_update deletes */
            dc_keeps(dc, clip);
    }
    if (clip)
        dc_region(dc, clip, own ? own->outside : (flags & DCX_EXCLUDERGN) != 0);
    gdi_cursor(mouse_x, mouse_y, 0);
    gdi_hold_dc(dc, 1);
    return dc;
}
EXPORT HDC WINAPI GetDC(HWND h) { return GetDCEx(h, NULL, DCX_USESTYLE); }
EXPORT HDC WINAPI GetWindowDC(HWND h) { return GetDCEx(h, NULL, DCX_WINDOW | DCX_USESTYLE); }

EXPORT int WINAPI ReleaseDC(HWND h, HDC dc)
{
    struct wnd *w = W(gdi_dc_window(dc));
    if (is_own(w, dc))
        return 1;
    dc_leaves(dc);
    if (!w)                             /* the window is gone, but not its class's DC */
        for (struct cls *c = classes; c; c = c->next)
            if (c->own.dc == dc)
                return 0;
    return gdi_hold_dc(dc, 0) && w;
}

/* A child paints before its parent has: the parent, which draws over its
 * children, has no more to paint there (Windows 98 SE). */
static void update_parents(struct wnd *w)
{
    if (!w->upd.n)
        return;
    struct rl l;
    l.n = 0;
    for (struct wnd *p = w; ISCHILD(p) && (p = p->parent) != NULL && p != desktop;) {
        if (!p->upd.n || (p->style & WS_CLIPCHILDREN))
            continue;
        if (!l.n) {
            /* only where the child can be seen: under one that is wider than
             * its parent's client area the scroll bar is still to be drawn */
            RECT in = reach_in(w->parent);
            upd_get(w, &l);
            rl_and(&l, &w->wr);
            rl_and(&l, &in);
            if (!l.n)
                return;
        }
        upd_sub(p, &l);
        if (!p->upd.n && p->need_nc)
            p->need_nc = NC_WITH_PAINT;
    }
}

static BOOL update_one(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (upd_pending(w) && visible_chain(w)) {
        update_parents(w);
        SendMessageA(h, WM_PAINT, 0, 0);
    } else if (w->need_nc == NC_NOW)
        nc_paint(w);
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
EXPORT_TURN BOOL WINAPI UpdateWindow(HWND h)
{
    USER_TURN;
    struct wnd *w = W(h);
    if (w)
        update_tree(w);
    return w != NULL;
}

static void internal_walk(struct wnd *w, int on, int f)
{
    w->upd.internal = (unsigned char)on;
    if (on) {
        wake(w->tid);
        qs_mark(w->tid, QS_PAINT);
    }
    if (w->iconic || (f & INV_ALONE) || ((w->style & WS_CLIPCHILDREN) && !(f & INV_ALL)))
        return;
    for (struct wnd *c = w->child; c; c = c->next)
        if (ISVIS(c))
            internal_walk(c, on, f);
}

EXPORT_TURN BOOL WINAPI RedrawWindow(HWND h, const RECT *r, HRGN rgn, UINT f)
{
    USER_TURN;
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return FALSE;
    int kids = f & RDW_NOCHILDREN ? INV_ALONE : f & RDW_ALLCHILDREN ? INV_ALL : 0;
    /* Only an unbounded desktop redraw with ALLCHILDREN fans out
     * across top-level windows on SE. InvalidateRect(NULL) uses it. */
    int desktop_only = (f & RDW_INVALIDATE) && w == desktop && (r || rgn || kids != INV_ALL);
    if (desktop_only)
        kids = INV_ALONE;
    if (f & RDW_INVALIDATE) {
        struct rl l;
        if (visible_chain(w) && inv_region(w, r, rgn, (f & RDW_FRAME) != 0, &l))
            inv_in(w, &l, kids | (f & RDW_ERASE ? INV_ERASE : 0) | (f & RDW_FRAME ? INV_NC : 0) |
                   (w == desktop && !desktop_only ? INV_CUT : 0));
    } else if (f & RDW_VALIDATE) {
        val_window(w, r, rgn, kids);
        if (f & RDW_NOERASE)
            w->upd_erase = 0;
        if (f & RDW_NOFRAME)
            w->need_nc = 0;
    }
    if ((f & RDW_INTERNALPAINT) && visible_chain(w))
        internal_walk(w, 1, kids);
    else if (f & RDW_NOINTERNALPAINT)
        internal_walk(w, 0, kids);
    if (f & RDW_UPDATENOW) {
        if (f & RDW_NOCHILDREN) update_one(w->h);
        else update_tree(w);
    } else if ((f & RDW_ERASENOW) && !desktop_only) {
        /* A parent painting across this child must go first. */
        for (struct wnd *p = w->parent; p && p != desktop; p = p->parent)
            if (!(p->style & WS_CLIPCHILDREN) && upd_meets(p, &w->wr))
                return TRUE;
        erase_now(w, (f & RDW_ALLCHILDREN) != 0);
    }
    return TRUE;
}

static void move_children(struct wnd *w, int dx, int dy);

/* what is on the screen at to, less (dx, dy), goes to to. The caret of a
 * window in w is off meanwhile. */
static void move_pixels(const struct rl *to, int dx, int dy, struct wnd *w)
{
    if (dos_screen)
        return;
    RECT b;
    rl_box(to, &b);
    saves_quiet++;                      /* the callers note it */
    int caret = caret_away(w);
    HDC dc = gdi_screen_dc(desktop->h);
    gdi_set_vis(dc, 0, 0, to->r, to->n);
    gdi_cursor(mouse_x, mouse_y, 0);
    BitBlt(dc, b.left, b.top, rc_w(&b), rc_h(&b), dc, b.left - dx, b.top - dy, SRCCOPY);
    DeleteDC(dc);
    if (caret)
        caret_back();
    saves_quiet--;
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
        RedrawWindow(was, NULL, NULL, RDW_WHOLE);
    return TRUE;
}

/* SE tests the original scroll argument against the previous screen
 * rectangle for WM_MOVE. The actual displacement uses client coordinates. */
static void children_moved(struct wnd *w, const RECT *from, int dx, int dy)
{
    HWND next, h = w->h;
    for (struct wnd *c = w->child; c; c = next ? W(next) : NULL) {
        RECT r = c->wr;
        next = c->next ? c->next->h : NULL;
        rc_off(&r, -dx, -dy);
        if (!from || rc_meet(&r, from))
            send_place(c);
        if (W(h) != w)
            return;
    }
}

/* r stays inside by, which has w's client coordinates (NULL: no limit) */
static void cut_to(RECT *r, const RECT *by, const struct wnd *w)
{
    if (!by)
        return;
    RECT x = *by;
    rc_off(&x, w->cr.left, w->cr.top);
    if (!rc_and(r, r, &x))
        rc_set(r, 0, 0, 0, 0);
}

/* The rules of ScrollDC below with the window's region: what gets no
 * pixels is to be painted, and what was to be painted moves along, too.
 * Returns the kind of the region that is to be painted now. */
EXPORT_TURN int WINAPI ScrollWindowEx(HWND h, int dx, int dy, const RECT *scroll, const RECT *clip, HRGN upd, RECT *ur, UINT f)
{
    USER_TURN;
    struct wnd *w = W(h);
    if (!w)
        return ERROR;
    RECT from, lim = w->cr, to;
    cut_to(&lim, clip, w);
    from = lim;
    cut_to(&from, scroll, w);
    to = from;
    rc_off(&to, dx, dy);
    if (!rc_and(&to, &to, &lim))
        rc_set(&to, 0, 0, 0, 0);
    struct rl seen, got, want, late, m;
    unsigned lost = rl_lost;
    DWORD style = w->style;
    if (f & SW_SCROLLCHILDREN)          /* they move with it: their pixels too */
        w->style &= ~WS_CLIPCHILDREN;
    vis_region(w, CLIENT_AREA, NULL, &seen);
    w->style = style;
    rl_copy(&got, &seen);
    rl_and(&got, &from);
    rl_off(&got, dx, dy);
    rl_and(&got, &to);
    rl_and_rl(&got, &seen);
    if (rl_lost != lost)                /* not to be relied on: all is drawn */
        got.n = 0;
    rl_set(&want, &from);
    rl_set(&m, &to);
    rl_add(&want, &m);
    rl_and_rl(&want, &seen);
    for (int i = 0; i < got.n; i++)
        rl_sub(&want, &got.r[i]);
    if (got.n && (dx | dy))
        move_pixels(&got, dx, dy, w);
    /* what waited to be painted moves, and stays where it was */
    late.n = 0;
    if (w->upd.n) {
        upd_get(w, &late);
        rl_and(&late, &from);
        rl_off(&late, dx, dy);
        rl_and(&late, &to);
        rl_add(&want, &late);
    }
    rl_merge(&want, 0);
    saves_above(w, &from);
    saves_above(w, &to);
    int move = (f & SW_SCROLLCHILDREN) && (!scroll || visible_chain(w));
    if (move)
        for (struct wnd *c = w->child; c; c = c->next) {
            if (scroll && !rc_meet(&c->wr, &from))
                continue;
            rc_off(&c->wr, dx, dy);
            rc_off(&c->cr, dx, dy);
            upd_shift(c, dx, dy);
            move_children(c, dx, dy);
            vis_gen++;
        }
    if (upd || ur) {
        rl_copy(&m, &want);
        if (w->upd.n) {
            upd_get(w, &late);
            rl_add(&m, &late);
        }
        rl_and_rl(&m, &seen);
        rl_off(&m, -w->cr.left, -w->cr.top);
        if (ur) {
            rc_set(ur, 0, 0, 0, 0);
            if (m.n)
                rl_box(&m, ur);
        }
        if (upd)
            rl_to_rgn(&m, upd);
    }
    if (want.n && (f & SW_INVALIDATE) && visible_chain(w))
        inv_in(w, &want, f & SW_ERASE ? INV_ERASE : 0);
    int kind = want.n > 1 ? COMPLEXREGION : want.n ? SIMPLEREGION : NULLREGION;
    if (move)
        children_moved(w, scroll, dx, dy);
    return kind;
}

/* ScrollWindow counts in the coordinates of the window's own DC, if it has
 * one; ScrollWindowEx always in pixels (Windows 98 SE) */
EXPORT_TURN BOOL WINAPI ScrollWindow(HWND h, int dx, int dy, const RECT *r, const RECT *c)
{
    USER_TURN;
    struct wnd *w = W(h);
    struct own_dc *own = w ? own_of(w) : NULL;
    RECT pr, pc;
    if (own && own->dc && own->h == h) {
        POINT p[2] = { { 0, 0 }, { dx, dy } };
        LPtoDP(own->dc, p, 2);
        dx = p[1].x - p[0].x;
        dy = p[1].y - p[0].y;
        if (r) {
            pr = *r;
            LPtoDP(own->dc, (POINT *)&pr, 2);
        }
        if (c) {
            pc = *c;
            LPtoDP(own->dc, (POINT *)&pc, 2);
        }
        r = r ? &pr : NULL;
        c = c ? &pc : NULL;
    }
    return ScrollWindowEx(h, dx, dy, r, c, NULL, NULL, SW_INVALIDATE | SW_ERASE | (r ? 0 : SW_SCROLLCHILDREN)) != ERROR;
}

/* Only what is inside the clip rectangle and can be seen moves. Of that
 * area and the one it moves to, what gets no such pixels is to be painted,
 * and keeps what it had: also where another window covers the source. The
 * regions are in device coordinates. As Windows 98 SE does it
 * (docs/testing/gd5429.md, "ScrollDC"). */
EXPORT_TURN BOOL WINAPI ScrollDC(HDC dc, int dx, int dy, const RECT *r, const RECT *c, HRGN upd, RECT *ur)
{
    USER_TURN;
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
        BitBlt(dc, to.left, to.top, rc_w(&to), rc_h(&to), dc, to.left - dx, to.top - dy, SRCCOPY);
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
