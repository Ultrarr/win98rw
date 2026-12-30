/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* --------------------------------------------------------------- z-order */

/* a place in the Z order that is no window: HWND_TOP and the like */
static int z_name(HWND after) { return after == HWND_TOP || after == HWND_BOTTOM || after == HWND_TOPMOST || after == HWND_NOTOPMOST; }

static void unlink_w(struct wnd *w)
{
    if (!w->parent)
        return;
    vis_gen++;
    struct wnd **pp = &w->parent->child;
    while (*pp && *pp != w)
        pp = &(*pp)->next;
    if (*pp)
        *pp = w->next;
    w->next = NULL;
}

/* The shell's desktop window (SetShellWindow): it stays below the other
 * top-level windows. */
static struct wnd *shell_w;

/* after: NULL = top (below the topmost windows unless w is topmost), HWND_BOTTOM */
static void link_w(struct wnd *w, struct wnd *after, int bottom)
{
    vis_gen++;
    struct wnd **pp = &w->parent->child;
    if (w == shell_w)
        bottom = 1;
    else if (after && after == shell_w)
        after = NULL, bottom = 1;
    if (bottom) {
        while (*pp && (*pp != shell_w || w == shell_w)) pp = &(*pp)->next;
    } else if (after) {
        while (*pp && *pp != after) pp = &(*pp)->next;
        if (*pp) pp = &(*pp)->next;
    } else if (!(w->exstyle & WS_EX_TOPMOST)) {
        while (*pp && ((*pp)->exstyle & WS_EX_TOPMOST)) pp = &(*pp)->next;
    }
    w->next = *pp;
    *pp = w;
}

/* ---- the group of an owner: a window and all that it owns, and those own.
 * Windows 98 SE keeps them together, each above its owner, and moves them
 * together in the Z order (WNDSTATE). */


static int in_family(struct wnd *x, struct wnd *w)      /* w itself, or owned by it */
{
    for (int n = 0; x && n < 32; n++, x = x->owner)
        if (x == w)
            return 1;
    return 0;
}

static int family_topmost(struct wnd *w, int on)        /* says if one was not so yet */
{
    int n = 0;
    for (struct wnd *x = desktop->child; x; x = x->next)
        if (TOPMOST(x) != on && in_family(x, w)) {
            x->exstyle ^= WS_EX_TOPMOST;
            n++;
        }
    return n;
}

/* the members in their order: those x owns, topmost first, then x */
static struct wnd **group_put(struct wnd **pp, struct wnd *group, struct wnd *x, struct wnd *w, int key)
{
    for (;;) {
        struct wnd *best = NULL;
        int bk = 0;
        for (struct wnd *m = group; m; m = m->gnext) {
            if (m->owner != x || m->gdone)
                continue;
            int k = in_family(w, m) ? key : m->oz;      /* the branch of w goes where w goes */
            if (!best || k < bk)
                best = m, bk = k;
        }
        if (!best)
            break;
        best->gdone = 1;
        pp = group_put(pp, group, best, w, key);
    }
    *pp = x;
    return &x->gord;
}

/* the last topmost window that is not of w's group: a window that goes to
 * the top stands below it; NULL if there is none */
static struct wnd *last_topmost(struct wnd *root)
{
    struct wnd *last = NULL;
    for (struct wnd *s = desktop->child; s && TOPMOST(s); s = s->next)
        if (!in_family(s, root))
            last = s;
    return last;
}

static struct wnd *group_root(struct wnd *w)
{
    for (int n = 0; w->owner && w->owner->parent == desktop && n < 32; n++)
        w = w->owner;
    return w;
}

/* the group of w in the order it gets when w goes below after (NULL: to
 * the top; bottom: to the bottom), linked by gord: the branch w is in
 * takes, among those of the same owner, the place that follows from w's
 * own. *at: the last window above that place that is no member. */
static struct wnd *group_order(struct wnd *w, struct wnd *after, int bottom, struct wnd **at)
{
    struct wnd *root = group_root(w), *group = NULL, *order = NULL;
    int key = bottom ? 0x7fffffff : -1, i = 0;
    *at = NULL;
    for (struct wnd *s = desktop->child; s; s = s->next) {
        s->oz = 2 * i++;
        s->gdone = 0;
    }
    for (struct wnd *s = desktop->child; s; s = s->next)
        if (in_family(s, root))
            s->gnext = group, group = s;
    if (after) {
        key = after->oz + 1;
        for (struct wnd *s = desktop->child; s; s = s->next) {
            if (!in_family(s, root))
                *at = s;
            if (s == after)
                break;
        }
    }
    root->gdone = 1;
    *group_put(&order, group, root, w, key) = NULL;
    return order;
}

/* w goes below after and its group with it, one after the other, as
 * Windows 98 SE does it: a member that already stands below the one before
 * it stays (zmoved: it did not). Topmost members only move with a topmost
 * w. Returns the group (gnext) with the old places in oz, the new ones in
 * nz. */
static struct wnd *group_move(struct wnd *w, struct wnd *after, int bottom)
{
    struct wnd *at, *order = group_order(w, after, bottom, &at), *group = NULL;
    for (struct wnd *m = order; m; m = m->gord) {
        m->zmoved = 0;
        m->gnext = group, group = m;
    }
    for (int top = TOPMOST(w); top >= 0; top--) {       /* the topmost ones, the others */
        struct wnd *prev = NULL;
        int first = 1;
        for (struct wnd *m = order; m; m = m->gord) {
            if (TOPMOST(m) != top)
                continue;
            if (first && bottom && !top) {
                for (struct wnd *s = desktop->child; s && s != shell_w; s = s->next)
                    if (!s->gdone)      /* no member */
                        prev = s;
            } else if (first && at && top == TOPMOST(w))
                prev = at;
            else if (first && !top)
                for (struct wnd *s = desktop->child; s; s = s->next)
                    prev = TOPMOST(s) ? s : prev;
            first = 0;
            struct wnd *was = NULL;
            for (struct wnd *s = desktop->child; s && s != m; s = s->next)
                was = s;
            if (prev != m && prev != was) {
                m->zmoved = 1;
                unlink_w(m);
                m->next = prev ? prev->next : desktop->child;
                *(prev ? &prev->next : &desktop->child) = m;
            }
            prev = m;
        }
    }
    int i = 0;
    for (struct wnd *s = desktop->child; s; s = s->next)
        s->nz = 2 * i++;
    vis_gen++;
    return group;
}

/* m, one of a group that moved in the Z order, and its siblings show what
 * they covered of each other before */
static void expose_order(struct wnd *m)
{
    struct rl l;
    for (struct wnd *s = m->parent->child; s; s = s->next) {
        if (s == m || (s->oz < m->oz) == (s->nz < m->nz) || !ISVIS(s) || !rc_meet(&s->wr, &m->wr))
            continue;
        struct wnd *up = s->oz < m->oz ? m : s;         /* this one came up */
        saves_above(up, up == m ? &s->wr : &m->wr);
        vis_region(up, WHOLE_WINDOW, up == m ? &s->wr : &m->wr, &l);
        expose_at(up, &l);
    }
}

/* w to its new place in the Z order (after: HWND_*, or a sibling's handle),
 * as Windows 98 SE does it. Returns the windows that moved (gnext), NULL if
 * none did; tells its own move from that of the group with SWP_NOOWNERZORDER. */
static struct wnd *z_move(struct wnd *w, HWND after, UINT f)
{
    struct wnd *a = NULL;
    int bottom = after == HWND_BOTTOM, topmost = TOPMOST(w), like_owner = 0;
    int alone = (f & SWP_NOOWNERZORDER) != 0;
    if (!z_name(after) && ((a = W(after)) == NULL || a->parent != w->parent))
        return NULL;
    if (w->parent == desktop) {
        int set = -1;
        if (after == HWND_TOPMOST || (a && TOPMOST(a) && !topmost))
            set = 1;
        else if (after == HWND_NOTOPMOST || (topmost && (bottom || (a && !TOPMOST(a)))))
            set = 0;
        if (after == HWND_NOTOPMOST && alone && !topmost)
            return NULL;
        /* on its own, it goes below the topmost windows and becomes one */
        like_owner = alone && after == HWND_TOP && !topmost && w->owner && TOPMOST(w->owner);
        if (set >= 0 && alone)
            w->exstyle = set ? w->exstyle | WS_EX_TOPMOST : w->exstyle & ~WS_EX_TOPMOST;
        else if (set >= 0) {
            struct wnd *r = w;          /* no longer topmost: nor are its owners */
            while (!set && r->owner && TOPMOST(r->owner))
                r = r->owner;
            if (!family_topmost(r, set) && after == HWND_NOTOPMOST)
                return NULL;            /* it was none: it stays where it is */
        }
        if (!alone && (w->owner || w->owns))
            return group_move(w, a, bottom);
    }
    struct wnd *next = w->next;
    int above = 1, i = 0;
    for (struct wnd *s = w->parent->child; s; s = s->next) {
        if (s == w)
            above = 0;
        s->above = above;
    }
    unlink_w(w);
    link_w(w, a, bottom);
    if (like_owner)
        w->exstyle |= WS_EX_TOPMOST;
    if (w->next == next)
        return NULL;
    for (struct wnd *s = w->parent->child; s; s = s->next) {
        s->nz = ++i;
        s->oz = s->above ? -1 : 1;
    }
    w->oz = 0;
    w->gnext = NULL;
    w->zmoved = 1;
    return w;
}

static void move_children(struct wnd *w, int dx, int dy)
{
    for (struct wnd *c = w->child; c; c = c->next) {
        rc_off(&c->wr, dx, dy);
        rc_off(&c->cr, dx, dy);
        upd_shift(c, dx, dy);
        move_children(c, dx, dy);
    }
}

static void repaint_whole(struct wnd *w)
{
    struct rl l;
    rl_set(&l, &w->wr);
    if (l.n && visible_chain(w))
        inv_in(w, &l, INV_ERASE | INV_NC | INV_ALL);
}

/* SetWindowPos that shows, moves or sizes a window of this thread draws
 * the frames and erases the background of what it uncovered or changed
 * before it returns (WM_NCPAINT, WM_ERASEBKGND); WM_PAINT comes later,
 * from the queue. So does Windows (other threads' windows get it as
 * WM_SYNCPAINT; not with SWP_DEFERERASE), and programs draw into a window
 * with GetDC right after ShowWindow: InstallShield 5's full-screen wizard
 * panel paints its picture that way, and a later erase made it black.
 *
 * The children only under a parent that clips them (or with all): under
 * one that does not, they wait for the parent's WM_PAINT, which draws over
 * them. Half-Life's menu buttons erase with BeginPaint in WM_ERASEBKGND;
 * erased this early, the button was left valid and never got the WM_PAINT
 * that draws its label. */
static void erase_now(struct wnd *w, int all)
{
    if (!ISVIS(w) || PARKED(w))
        return;
    HWND h = w->h, ch;
    if (w->tid == GetCurrentThreadId()) {
        if (w->need_nc == NC_NOW || (w->need_nc && upd_pending(w)))
            nc_paint_update(w);
        if ((w = W(h)) != NULL && w->upd_erase && w->upd.n) {
            HDC dc = erase_update(h, w);
            w = W(h);
            update_dc_done(w, dc);
        }
        if (!w)
            return;
        if (w->upd.n && !upd_meets(w, &w->cr))
            upd_clear(w);               /* it was only the frame */
    }
    if (all || (w->style & WS_CLIPCHILDREN))
        for (struct wnd *c = w->child; c; c = W(ch) ? c->next : NULL) {
            /* most have nothing to do, and there may be hundreds */
            while (c && !c->need_nc && !c->upd.n && !(c->child && (all || (c->style & WS_CLIPCHILDREN))))
                c = c->next;
            if (!c)
                break;
            ch = c->h;
            erase_now(c, all);
        }
}

/* WM_GETMINMAXINFO: a window with a sizing border, or an overlapped
 * one, keeps its size between the tracking limits it gives */
static void maximize(struct wnd *w, int show, UINT flags);
static int in_show;                     /* inside ShowWindow */
static int has_minmax(DWORD style) { return (style & WS_THICKFRAME) || !(style & (WS_POPUP | WS_CHILD)); }
/* The defaults a window hears with it. Maximized, its border goes outside
 * its parent's client area, the work area for a window with a maximize box
 * (a pop-up needs a caption too), else the screen. Without a caption it may
 * get as small as its border. */
void minmax_default(struct wnd *w, MINMAXINFO *mm)
{
    RECT a = w->parent->cr;
    if (w->parent != desktop)
        rc_off(&a, -a.left, -a.top);
    else if ((w->style & WS_MAXIMIZEBOX) && (has_caption(w) || !(w->style & WS_POPUP)))
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0);
    int iconic = w->iconic;
    w->iconic = 0;                      /* the border is that of the window it becomes */
    int b = border_w(w);
    w->iconic = iconic;
    memset(mm, 0, sizeof *mm);
    mm->ptMaxPosition.x = a.left - b;
    mm->ptMaxPosition.y = a.top - b;
    mm->ptMaxSize.x = rc_w(&a) + 2 * b;
    mm->ptMaxSize.y = rc_h(&a) + 2 * b;
    mm->ptMinTrackSize.x = w->style & WS_CAPTION ? GetSystemMetrics(SM_CXMINTRACK) : 2 * b;
    mm->ptMinTrackSize.y = w->style & WS_CAPTION ? GetSystemMetrics(SM_CYMINTRACK) : 2 * b;
    mm->ptMaxTrackSize.x = GetSystemMetrics(SM_CXMAXTRACK);
    mm->ptMaxTrackSize.y = GetSystemMetrics(SM_CYMAXTRACK);
}
static void minmax_ask(struct wnd *w, MINMAXINFO *mm)
{
    minmax_default(w, mm);
    SendMessageA(w->h, WM_GETMINMAXINFO, 0, (LPARAM)mm);
}
/* Windows 98 lets a window be bigger than the default tracking limit
 * (the screen plus the frame): only a limit the window set itself holds */
static void minmax_clamp(const MINMAXINFO *mm, int *cx, int *cy)
{
    if (mm->ptMaxTrackSize.x != GetSystemMetrics(SM_CXMAXTRACK) && *cx > mm->ptMaxTrackSize.x) *cx = mm->ptMaxTrackSize.x;
    if (mm->ptMaxTrackSize.y != GetSystemMetrics(SM_CYMAXTRACK) && *cy > mm->ptMaxTrackSize.y) *cy = mm->ptMaxTrackSize.y;
    if (*cx < mm->ptMinTrackSize.x) *cx = mm->ptMinTrackSize.x;
    if (*cy < mm->ptMinTrackSize.y) *cy = mm->ptMinTrackSize.y;
}

/* Hiding and destroying the same window must agree on the next one.
 * Otherwise closing a splash screen can give the foreground to the
 * taskbar before the application shows its main window. A disabled window
 * is not the next one: the owner of a modal dialog that ended without
 * EndDialog. */
static struct wnd *activation_fallback(struct wnd *closing)
{
    int family = !closing->iconic && !closing->destroying;      /* a window it owns can follow a hidden one */
    struct wnd *o = closing->owner;     /* a dialog's owner before any other, a minimized one's after */
    if (o && (!ISVIS(o) || (o->style & WS_DISABLED) || o->iconic))
        o = NULL;
    if (o && !closing->iconic)
        return o;
    struct wnd *icon = NULL;            /* a minimized one of the same thread, if there is nothing else */
    struct wnd *tool = NULL;            /* one of the same process that was active before, if there is no other */
    for (struct wnd *s = desktop->child; s; s = s->next)
        if (s != closing && s != o && ISVIS(s) && !(s->style & WS_DISABLED) && (family || !in_family(s, closing))) {
            if (s->iconic) {
                if (!icon && !closing->iconic && s->tid == closing->tid)
                    icon = s;
                continue;
            }
            if (!(s->exstyle & WS_EX_TOOLWINDOW))
                return s;
            if (!tool && s->pid == closing->pid && s->was_active)
                tool = s;
        }
    return o ? o : tool ? tool : icon;
}

void activate_next(struct wnd *closing) { activate(activation_fallback(closing), 0); }

/* One window of a SetWindowPos or of a batch (EndDeferWindowPos) on its way
 * to its new place. Windows 98 SE takes a batch in steps, each over all
 * its windows in the order they were given (DEFERTST): every window hears
 * WM_WINDOWPOSCHANGING and WM_NCCALCSIZE with everything still in its old
 * place, then they all move, then what they uncovered is erased, once, and
 * then each hears WM_WINDOWPOSCHANGED. A window that is destroyed on the
 * way (h: NULL) is left out. */
struct place {
    HWND h, after;
    UINT f;                             /* the caller's; from place_ask on, what is left to do */
    WINDOWPOS wp;
    RECT wr, cr;                        /* where it goes, on the screen, */
    RECT from, to;                      /* the pixels of its old client area that stay valid, and where they go */
    int px, py;                         /* with its parent's client area here */
    HWND given;                         /* the hwndInsertAfter of WM_WINDOWPOSCHANGING */
    RECT was;                           /* the window before */
    struct part { int at, n; } old, now, kept;  /* in struct pixels: what could be seen of it, what can, the pixels it kept */
    int draw, copy, gone;               /* something is to be drawn; its pixels may go along; it left its place */
    struct wnd *group;                  /* what moved with it in the Z order (gnext) */
    int moved, sized, zchanged, reordered, now_vis, hidden_pos;
    UINT client;                        /* SWP_NOCLIENTSIZE, SWP_NOCLIENTMOVE */
};

/* the window may change its place, its size and the flags, and says where
 * its client area goes; nothing moves yet */
static void place_ask(struct place *p)
{
    HWND h = p->h;
    struct wnd *w = W(h);
    p->h = NULL;
    if (!w)
        return;
    WINDOWPOS *wp = &p->wp;
    if (!(wp->flags & SWP_NOSENDCHANGING)) {
        SendMessageA(h, WM_WINDOWPOSCHANGING, 0, (LPARAM)wp);
        if (!(w = W(h)))
            return;
        if (wp->hwndInsertAfter != p->given)
            p->after = wp->hwndInsertAfter;
    }
    /* a minimized window keeps its size, and a parked one its place; asked
     * to move, it hears of a move all the same */
    int asked = 0;
    if (w->iconic) {
        asked = PARKED(w) && !(wp->flags & SWP_NOMOVE) && (wp->x != w->wr.left || wp->y != w->wr.top);
        wp->cx = GetSystemMetrics(SM_CXMINIMIZED);
        wp->cy = GetSystemMetrics(SM_CYMINIMIZED);
        if (PARKED(w))
            wp->x = wp->y = PARK_AT;
    }
    UINT f = wp->flags;
    int px = p->px = w->parent->cr.left, py = p->py = w->parent->cr.top;
    /* WM_WINDOWPOSCHANGING had the caller's numbers; what is kept is the window's */
    if (f & SWP_NOMOVE) { wp->x = w->wr.left - px; wp->y = w->wr.top - py; }
    if (f & SWP_NOSIZE) { wp->cx = rc_w(&w->wr); wp->cy = rc_h(&w->wr); }
    /* nothing to draw: the parent is hidden, or the window is and stays so */
    p->hidden_pos = (w->parent != desktop && !visible_chain(w->parent)) ||
                    (!(w->style & WS_VISIBLE) && !(f & SWP_SHOWWINDOW));
    /* showing a shown window, hiding a hidden one, changes nothing */
    if ((f & SWP_SHOWWINDOW) && (w->style & WS_VISIBLE))
        f &= ~SWP_SHOWWINDOW;
    if ((f & SWP_HIDEWINDOW) && !(w->style & WS_VISIBLE))
        f &= ~SWP_HIDEWINDOW;
    if (wp->cx < 0) wp->cx = 0;
    if (wp->cy < 0) wp->cy = 0;
    RECT old = w->wr, oc = w->cr, cr = oc;
    p->moved = asked || wp->x != old.left - px || wp->y != old.top - py;
    p->sized = wp->cx != rc_w(&old) || wp->cy != rc_h(&old);
    RECT wr;
    rc_set(&wr, px + wp->x, py + wp->y, px + wp->x + wp->cx, py + wp->y + wp->cy);
    if (p->sized || (f & SWP_FRAMECHANGED)) {
        if (!client_for(w, &wr, &old, &oc, wp, &cr, &p->from, &p->to))
            return;
    } else {                            /* only moved: the client area goes along */
        rc_off(&cr, wr.left - old.left, wr.top - old.top);
        p->from = old;                  /* and the frame */
        p->to = wr;
    }
    p->client = (rc_w(&cr) == rc_w(&oc) && rc_h(&cr) == rc_h(&oc) ? SWP_NOCLIENTSIZE : 0) |
                (cr.left == oc.left && cr.top == oc.top && !asked ? SWP_NOCLIENTMOVE : 0);
    p->wr = wr;
    p->cr = cr;
    p->f = f;
    p->h = h;
}

/* The rectangles that the windows of a batch had and have on the screen. A
 * list for each would be 1.5 KB a window. */
struct pixels {
    RECT *r;
    int n, cap;
    RECT few[8];
};

/* l into the list; n < 0: no memory */
static struct part pixels_note(struct pixels *x, const struct rl *l)
{
    struct part none = { 0, -1 }, here;
    if (x->n + l->n > x->cap) {
        int cap = 2 * (x->n + l->n);
        RECT *r = mem_alloc_raw((unsigned)cap * sizeof *r);
        if (!r)
            return none;
        memcpy(r, x->r, (unsigned)x->n * sizeof *r);
        if (x->r != x->few)
            mem_free(x->r);
        x->r = r;
        x->cap = cap;
    }
    memcpy(x->r + x->n, l->r, (unsigned)l->n * sizeof *l->r);
    here.at = x->n;
    here.n = l->n;
    x->n += l->n;
    return here;
}

/* and back; r: in its place without memory */
static void pixels_get(const struct pixels *x, struct part a, const RECT *r, struct rl *l)
{
    if (a.n < 0) {
        rl_set(l, r);
        return;
    }
    l->n = a.n;
    memcpy(l->r, x->r + a.at, (unsigned)a.n * sizeof *l->r);
}

/* what can be seen of it before anything moves */
static void place_see(struct place *p, struct pixels *x)
{
    struct wnd *w = W(p->h);
    struct rl seen;
    unsigned lost = rl_lost;
    if (!w)
        return;
    vis_region(w, WHOLE_WINDOW, NULL, &seen);
    p->old = pixels_note(x, &seen);
    p->copy = rl_lost == lost;          /* a list that was too short is not to be relied on */
    p->was = w->wr;
}

/* its picture, and those of the windows above and below. off: what it no
 * longer covers and no picture has given back */
static void __attribute__((noinline)) place_saves(struct wnd *w, const struct rl *seen, const struct rl *now, int gone, struct rl *off)
{
    rl_copy(off, seen);
    for (int i = 0; i < now->n; i++)
        rl_sub(off, &now->r[i]);
    if (w->save && gone && off->n)
        save_back(w, off);
    if (w->parent == desktop)
        saves_below(w, off);
}

/* What of the old pixels of p[i] can be used in its new place goes there.
 * p[from] to p[i - 1] are done and have moved as well. As on Windows 98
 * SE (MOVETEST) a pixel is not kept where one of them has put its own
 * already, or where one of them was before. */
static void place_copy(struct place *p, int from, int i, struct pixels *x)
{
    struct place *q = &p[i];
    struct wnd *w = W(q->h);
    struct rl seen, now, kept, off;
    unsigned lost = rl_lost;
    if (!w || !q->draw)
        return;
    pixels_get(x, q->old, &q->was, &seen);
    for (int k = 0; k < from; k++) {    /* top-level: these are drawn already, over it */
        struct wnd *u = p[k].draw ? W(p[k].h) : NULL;
        if (u && ISVIS(u))
            rl_sub(&seen, &u->wr);
    }
    vis_region(w, WHOLE_WINDOW, NULL, &now);
    q->now = pixels_note(x, &now);
    if (nsaves) {
        int drawn = w->save && q->gone;     /* as on Windows 98 SE: it is drawn again where it goes */
        place_saves(w, &seen, &now, q->gone, &off);
        q->old = pixels_note(x, &off);
        if (drawn)
            return;
    }
    if (!q->copy || q->old.n < 0 || rl_lost != lost || !seen.n || !now.n)
        return;
    int dx = q->to.left - q->from.left, dy = q->to.top - q->from.top;
    rl_copy(&kept, &seen);
    rl_and(&kept, &q->from);
    for (int k = from; k < i; k++)
        for (int j = 0; j < p[k].kept.n; j++)
            if (rc_meet(&q->from, &x->r[p[k].kept.at + j]))
                rl_sub(&kept, &x->r[p[k].kept.at + j]);
    rl_off(&kept, dx, dy);
    rl_and(&kept, &q->to);
    rl_and_rl(&kept, &now);
    for (int k = from; k < i; k++)
        if (p[k].draw && rc_meet(&q->to, &p[k].was))
            rl_sub(&kept, &p[k].was);
    /* these were never drawn, or a parent that does not clip its children
     * will draw over them */
    for (struct wnd *u = w; u && u != desktop; u = u->parent)
        if (u == w || !(u->style & WS_CLIPCHILDREN)) {
            const RECT *r = upd_rects(u);
            for (int j = 0; j < u->upd.n; j++)
                rl_sub(&kept, &r[j]);
        }
    if (rl_lost != lost || !kept.n)
        return;
    q->kept = pixels_note(x, &kept);
    if (q->kept.n > 0 && (dx | dy))
        move_pixels(&kept, dx, dy, w);
}

/* The rest of the old and new places of p[from] to p[to - 1] is to be
 * painted: in the parent, and through it in the windows themselves and
 * those beside them. All at once, or as much as a list holds: each time
 * every child is looked at. */
static void place_expose(struct place *p, int from, int to, struct pixels *x)
{
    struct rl l, one;
    struct wnd *any = NULL;
    l.n = 0;
    for (int i = from; i < to; i++) {
        struct wnd *w = W(p[i].h);
        if (w && p[i].draw) {
            any = w;
            for (int see = 0; see < 2; see++) {
                pixels_get(x, see ? p[i].now : p[i].old, see ? &w->wr : &p[i].was, &one);
                for (int j = 0; j < p[i].kept.n; j++)
                    rl_sub(&one, &x->r[p[i].kept.at + j]);
                if (l.n)
                    rl_add(&l, &one);
                else
                    rl_copy(&l, &one);
            }
        }
        if (!l.n || (i < to - 1 && l.n <= RL_MAX / 2))
            continue;
        RECT box;
        rl_box(&l, &box);
        for (int k = from; k < to; k++)
            if (to > from + 1)          /* its own are out */
                for (int j = 0; j < p[k].kept.n; j++)
                    if (rc_meet(&box, &x->r[p[k].kept.at + j]))
                        rl_sub(&l, &x->r[p[k].kept.at + j]);
        expose_at(any, &l);
        l.n = 0;
    }
}

/* its place in the Z order, shown or hidden, its rectangles; what that
 * uncovers has to be painted (p->draw). Sends no messages. */
/* w is where it is to go already, as when it becomes the active window and
 * is the top one: it only hears of the call, and nothing that is known
 * about what can be seen of the windows goes out of date */
static int place_same(struct place *p, struct wnd *w)
{
    UINT f = p->f;
    if ((f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_FRAMECHANGED)) || p->px != w->parent->cr.left ||
        p->py != w->parent->cr.top || !EqualRect(&p->wr, &w->wr) || !EqualRect(&p->cr, &w->cr))
        return 0;
    if (f & SWP_NOZORDER)
        return 1;
    if (p->after != HWND_TOP || w->owner || w->owns || TOPMOST(w))
        return 0;
    struct wnd *s = w->parent->child;
    while (w->parent == desktop && s && TOPMOST(s))
        s = s->next;
    return s == w;
}

static void place_move(struct place *p, int draw)
{
    struct wnd *w = W(p->h);
    p->draw = 0;
    p->group = NULL;
    if (!w) {
        p->h = NULL;
        return;
    }
    if (place_same(p, w)) {
        p->reordered = p->zchanged = 0;
        p->now_vis = visible_chain(w);
        return;
    }
    UINT f = p->f;
    HWND after = p->after;
    RECT old = w->wr, oc = w->cr;
    int zchanged = 0;
    p->reordered = 0;
    struct wnd *group = NULL;           /* what moved in the Z order */
    if (!(f & SWP_NOZORDER)) {
        int topmost = TOPMOST(w);
        struct wnd *under = w->next;
        group = z_move(w, after, f);
        p->reordered = w->next != under || TOPMOST(w) != topmost;
        zchanged = (group && w->zmoved) || TOPMOST(w) != topmost;
    }
    p->zchanged = zchanged;
    if (f & SWP_SHOWWINDOW) {
        w->style |= WS_VISIBLE;
    }
    if (f & SWP_HIDEWINDOW) w->style &= ~WS_VISIBLE;
    w->wr = p->wr;
    w->cr = p->cr;
    int dx = w->parent->cr.left - p->px, dy = w->parent->cr.top - p->py;
    if (dx | dy) {                      /* the parent moved since place_ask */
        rc_off(&w->wr, dx, dy);
        rc_off(&w->cr, dx, dy);
        rc_off(&p->from, dx, dy);
        rc_off(&p->to, dx, dy);
    }
    upd_shift(w, w->cr.left - oc.left, w->cr.top - oc.top);
    if (w->upd.whole)
        upd_set_whole(w);
    move_children(w, w->cr.left - oc.left, w->cr.top - oc.top);
    /* what GetWindowPlacement tells of it */
    if (w->iconic) {
        w->has_min = 1;
        w->minpos.x = w->wr.left - w->parent->cr.left;
        w->minpos.y = w->wr.top - w->parent->cr.top;
    } else if ((w->style & WS_MAXIMIZE) && !(f & SWP_STATECHANGED) && (p->moved || p->sized)) {
        RECT wa;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        w->has_max = ISCHILD(w) || !EqualRect(&w->wr, &wa);
        w->maxpos.x = w->wr.left - w->parent->cr.left;
        w->maxpos.y = w->wr.top - w->parent->cr.top;
    }
    vis_gen++;
    p->now_vis = visible_chain(w);
    int placed = !EqualRect(&w->wr, &old);
    if (!ISVIS(w)) {                    /* hidden: nothing of it waits to be painted */
        upd_clear(w);
        w->upd_erase = w->need_nc = 0;
    }
    if (group && nsaves)
        saves_order();
    if (placed || (f & (SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW))) {
        saves_above(w, &old);
        saves_above(w, &w->wr);
    }
    if (draw && (f & SWP_SHOWWINDOW))
        save_take(w);
    int gone = placed || zchanged || !ISVIS(w);
    if (w->save && gone && !draw)       /* the screen stays as it is */
        save_drop(w);
    if (draw) {
        /* Recalculating an unchanged top-level frame keeps its pixels.
         * The children can still have their own pending updates. */
        int frame = (f & SWP_FRAMECHANGED) &&
                    (w->parent != desktop || w->need_nc || p->client != SAME_CLIENT ||
                     (f & (SWP_NOCOPYBITS | SWP_STATECHANGED)) ||
                     !EqualRect(&p->from, &oc) || !EqualRect(&p->to, &w->cr));
        if (placed || zchanged || frame || (f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW)))
            p->draw = 1;
        p->copy &= !(f & SWP_NOCOPYBITS);
        p->gone = gone && !(f & SWP_SHOWWINDOW);
        p->group = group;
    } else if (f & SWP_FRAMECHANGED)
        w->need_nc = NC_NOW;
    if ((p->now_vis || (f & SWP_HIDEWINDOW)) &&
        (placed || zchanged || (f & (SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW))))
        pointer_recheck();              /* also far from the pointer, as on Windows */
}

static int covers_screen(const RECT *r)
{
    return r->left <= 0 && r->top <= 0 && r->right >= scr_w && r->bottom >= scr_h;
}

/* the shell hears of it and it is activated: of a batch only the first
 * window that may be (*done) */
static void place_activate(struct place *p, int *done)
{
    HWND h = p->h;
    struct wnd *w = W(h);
    UINT f = p->f;
    if (ev_hooks && w) {
        HWND up = w->parent->h;
        if ((w->parts == 3 && !(p->client & SWP_NOCLIENTSIZE)) ||
            (has_caption(w) && (w->parts == 1 || (w->parts == 2 && p->client != SAME_CLIENT))))
            ev(EVENT_OBJECT_REORDER, h, OBJID_WINDOW, 0);
        if (f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW))
            ev(f & SWP_SHOWWINDOW ? EVENT_OBJECT_SHOW : EVENT_OBJECT_HIDE, h, OBJID_WINDOW, 0);
        if (p->reordered)
            ev(EVENT_OBJECT_REORDER, up, OBJID_CLIENT, 0);
    }
    if ((w = W(h)) != NULL) {
        w->parts = 0;
        /* The taskbar goes behind a window as it grows to the whole screen
         * and comes back as it shrinks (Windows 98 SE, SCRPROBE). */
        if (!ISCHILD(w) && ISVIS(w) && covers_screen(&w->wr) != covers_screen(&p->was))
            shell_notify(covers_screen(&w->wr) ? W98RW_HSHELL_FULLSCREEN : W98RW_HSHELL_WINDOWED, h);
    }
    if ((f & (SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_HIDEWINDOW)) == SWP_NOACTIVATE || !(w = W(h)))
        return;
    /* the shell hears of a new window before it hears that it is the
     * active one */
    if ((f & SWP_SHOWWINDOW) && p->now_vis && SHELL_TOP(w) && !w->shell) {
        w->shell = 1;
        shell_notify(HSHELL_WINDOWCREATED, h);
        if (!(w = W(h)))
            return;
        if (w == active_w)              /* a dialog: it was made active first */
            shell_notify(HSHELL_WINDOWACTIVATED, h);
        if (!(w = W(h)))
            return;
    }
    /* hidden, it loses its taskbar button (Windows 98 SE, TASKPROBE) */
    if ((f & SWP_HIDEWINDOW) && w->shell) {
        w->shell = 0;
        shell_notify(HSHELL_WINDOWDESTROYED, h);
        if (!(w = W(h)))
            return;
    }
    if (*done || (f & SWP_NOACTIVATE))
        return;
    /* Activated before WM_WINDOWPOSCHANGED, whatever else the call does:
     * one that only moves it, also a hidden window, and one that hides it.
     * Hidden by ShowWindow: the next window is activated after it. */
    if ((f & SWP_HIDEWINDOW) && in_show)
        return;
    if (!ISCHILD(w)) {
        *done = 1;
        w->activating++;
        activate(w, 0);
        if ((w = W(h)) != NULL)
            w->activating--;
    } else {
        /* a child the call may activate hears of it (an MDI child becomes the active one) */
        *done = 1;
        SendMessageA(h, WM_CHILDACTIVATE, 0, 0);
    }
}

/* the frame and the background are drawn before WM_WINDOWPOSCHANGED: of
 * all the top-level windows that need it, or of the parent and, if it has
 * WS_CLIPCHILDREN, of its children. The first of a batch does it for all. */
static void place_erase(struct place *p)
{
    struct wnd *w;
    if ((p->f & (SWP_NOREDRAW | SWP_DEFERERASE)) || !(w = W(p->h)) || w->activating)
        return;
    /* Showing an already visible popup with no other change does
     * not flush pending erases for the thread. */
    if (w->parent == desktop && (p->wp.flags & SWP_SHOWWINDOW) && !(p->f & SWP_SHOWWINDOW) && !p->draw)
        return;
    if (w->parent != desktop) {
        w = w->parent;
        for (struct wnd *u = w; u->parent; u = u->parent)
            if (u->parent != desktop && !(u->parent->style & WS_CLIPCHILDREN) && upd_meets(u->parent, &u->wr))
                return;                 /* a parent will draw over it: it waits for that */
        if (visible_chain(w))
            erase_now(w, 0);
        return;
    }
    HWND h;
    for (w = desktop->child; w; w = W(h) ? w->next : NULL) {
        h = w->h;
        if (w->tid == GetCurrentThreadId())
            erase_now(w, 0);
    }
}

/* An overlapped window hears its first WM_SIZE and WM_MOVE from ShowWindow,
 * also after SetWindowPos has shown it, and then even when it is hidden */
static void tell_size(HWND h)
{
    struct wnd *w = W(h);
    if (!in_show || !w || !w->need_size)
        return;
    w->need_size = 0;
    send_size(w);
    if ((w = W(h)) != NULL)
        send_place(w);
}

static void place_tell(struct place *p)
{
    HWND h = p->h;
    struct wnd *w = W(h);
    UINT f = p->f;
    if (!w)
        return;
    p->wp.flags = (f & ~SAME_CLIENT) | (p->moved ? 0 : SWP_NOMOVE) | (p->sized ? 0 : SWP_NOSIZE) | (p->zchanged ? 0 : SWP_NOZORDER) |
                  (p->hidden_pos ? SWP_NOREDRAW : 0) | p->client;
    /* nothing changed: no WM_WINDOWPOSCHANGED */
    if (p->moved || p->sized || p->zchanged || (f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_FRAMECHANGED)) ||
        p->client != SAME_CLIENT) {
        SendMessageA(h, WM_WINDOWPOSCHANGED, 0, (LPARAM)&p->wp);
        if (p->moved || p->sized || (f & SWP_FRAMECHANGED))
            ev(EVENT_OBJECT_LOCATIONCHANGE, h, OBJID_WINDOW, 0);
    }
    /* only ShowWindow gives the active window up: hidden by SetWindowPos it
     * stays the active one */
    if (f & SWP_HIDEWINDOW)
        tell_size(h);
    if ((f & SWP_HIDEWINDOW) && in_show && (w = W(h)) != NULL && w == active_w)
        activate_next(w);
}

static void place_draw(struct place *p, int from, int to, struct pixels *x)
{
    for (int i = from; i < to; i++)
        place_copy(p, from, i, x);
    place_expose(p, from, to, x);
    for (int i = from; i < to; i++) {
        struct wnd *w = W(p[i].h);
        if (!w)
            continue;
        if (p[i].draw && (p[i].f & SWP_SHOWWINDOW) && w->parent == desktop && w->upd.n)
            upd_set_whole(w);           /* also what others cover (Windows 98 SE) */
        for (struct wnd *m = p[i].group; m; m = m->gnext)
            if (m != w && ISVIS(m))
                expose_order(m);
    }
}

#define PLACE_START(x) ((x)->r = (x)->few, (x)->n = 0, (x)->cap = (int)(sizeof (x)->few / sizeof *(x)->few))
static void place_end(struct pixels *x)
{
    if (x->r != x->few)
        mem_free(x->r);
}

static void place_all(struct place *p, int n)
{
    int done = 0;
    struct pixels x;
    int each = 0;                       /* top-level windows with pictures under them, or whose groups move along: one by one */
    PLACE_START(&x);
    for (int i = 0; i < n; i++)
        place_ask(&p[i]);
    for (int i = 0; i < n; i++) {
        struct wnd *w = W(p[i].h);
        p[i].copy = p[i].kept.n = p[i].old.n = p[i].now.n = 0;
        if (w && !(n == 1 && place_same(&p[i], w)))
            place_see(&p[i], &x);
        each |= w && w->parent == desktop && (nsaves || (p[i].f & (SWP_NOZORDER | SWP_SHOWWINDOW)) != SWP_NOZORDER);
    }
    for (int i = 0; i < n; i++) {
        struct wnd *w = W(p[i].h);
        for (int k = 0; k < i && w; k++)
            if (p[k].h == p[i].h) {     /* once more */
                if (!p[i].moved && !p[i].sized) {       /* asked for where it was: it stays where it is */
                    p[i].wr = w->wr;
                    p[i].cr = w->cr;
                } else
                    p[i].copy = p[k].copy = 0;
            }
        place_move(&p[i], !(p[i].f & SWP_NOREDRAW));
        if (each)
            place_draw(p, i, i + 1, &x);
    }
    if (!each)
        place_draw(p, 0, n, &x);
    place_end(&x);
    for (int i = 0; i < n; i++)
        place_activate(&p[i], &done);
    HWND last = NULL;                   /* the parent just done, for the rest of the batch */
    for (int i = 0; i < n; i++) {
        struct wnd *w = W(p[i].h);
        if (!w || (p[i].f & (SWP_NOREDRAW | SWP_DEFERERASE)) || w->parent->h == last)
            continue;
        last = w->parent->h;
        place_erase(&p[i]);
    }
    for (int i = 0; i < n; i++)
        place_tell(&p[i]);
}

/* What WM_WINDOWPOSCHANGING and WM_WINDOWPOSCHANGED name for after: the
 * window that a top-level one comes to stand below, not HWND_TOP and the
 * like (Windows 98 SE) */
static HWND place_below(struct wnd *w, HWND after, UINT f)
{
    if ((f & SWP_NOZORDER) || w->parent != desktop)
        return after;
    struct wnd *s = NULL, *root = f & SWP_NOOWNERZORDER ? w : group_root(w);
    if (after == HWND_BOTTOM) {
        for (struct wnd *x = desktop->child; x && x != shell_w; x = x->next)
            s = in_family(x, root) ? s : x;
    } else if (!z_name(after))
        return after;
    else if (after == HWND_NOTOPMOST || (after == HWND_TOP && !TOPMOST(w)))
        s = last_topmost(root);
    return s ? s->h : HWND_TOP;
}

static void place_set(struct place *p, HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    struct wnd *w = W(h);
    p->h = h;                           /* the numbers are 16 bits wide */
    p->after = after;
    p->given = w ? place_below(w, after, f) : after;
    p->wp = (WINDOWPOS){ h, p->given, (short)x, (short)y, (short)cx, (short)cy, f };
}

/* SetWindowPos of a window with an owner or owned ones, in the Z order:
 * its whole group goes, and Windows 98 SE treats it as a batch. Each hears
 * of its own place, in their new order, each below the one before it. */
#define GROUP_MAX 24
static BOOL place_group(struct wnd *w, HWND after, int x, int y, int cx, int cy, UINT f)
{
    HWND h = w->h, own[GROUP_MAX], prev;
    struct wnd *at, *a = z_name(after) ? NULL : W(after);
    int n = 0, me = 0, top[GROUP_MAX];
    /* topmost ones stay where they are when one that is not goes */
    int all = TOPMOST(w) || after == HWND_TOPMOST || (a && TOPMOST(a));
    for (struct wnd *m = group_order(w, a, after == HWND_BOTTOM, &at); m && n < GROUP_MAX; m = m->gord)
        if (m == w || all || !TOPMOST(m)) {
            if (m == w)
                me = n;
            top[n] = TOPMOST(m);
            own[n++] = m->h;
        }
    struct place *p = n ? mem_alloc_raw((unsigned)n * sizeof *p) : NULL;
    if (!p)
        return FALSE;
    prev = place_below(w, after, f);
    for (int i = 0; i < n; i++) {
        if (i == me)
            place_set(&p[i], h, after, x, y, cx, cy, f);
        else
            place_set(&p[i], own[i], prev, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (f & (SWP_NOREDRAW | SWP_NOSENDCHANGING)));
        p[i].wp.hwndInsertAfter = p[i].given = prev;
        prev = own[i];
    }
    for (int i = 0; i < n; i++) {
        place_ask(&p[i]);
        if (i != me) {
            p[i].f |= SWP_NOMOVE | SWP_NOSIZE;
            p[i].moved = p[i].sized = p[i].zchanged = 0;
            p[i].client = SAME_CLIENT;
        }
        p[i].draw = p[i].copy = p[i].kept.n = p[i].old.n = p[i].now.n = 0;
    }
    struct wnd *m = W(p[me].h);
    if (m) {
        struct pixels x;
        PLACE_START(&x);
        for (int i = 0; i < n; i++)
            if (W(p[i].h))
                W(p[i].h)->zmoved = 0;
        place_see(&p[me], &x);
        place_move(&p[me], !(p[me].f & SWP_NOREDRAW));
        place_draw(p, me, me + 1, &x);
        place_end(&x);
        for (int i = 0; i < n; i++)
            if (i != me && (m = W(p[i].h)) != NULL)
                p[i].zchanged = m->zmoved || TOPMOST(m) != top[i];
        int done = 0;
        place_activate(&p[me], &done);
        place_erase(&p[me]);
        for (int i = 0; i < n; i++)
            place_tell(&p[i]);
    }
    BOOL ok = p[me].h && ((f & SWP_HIDEWINDOW) || W(h));
    mem_free(p);
    return ok;
}

/* May w go below after? 0: no window, or the desktop: the call fails; -1:
 * no sibling of w, or a child to be topmost: the call does nothing and
 * says TRUE */
static int place_after(struct wnd *w, HWND after, UINT f)
{
    if ((f & SWP_NOZORDER) || after == HWND_TOP || after == HWND_BOTTOM)
        return 1;
    if (after == HWND_TOPMOST || after == HWND_NOTOPMOST)
        return w->parent != desktop ? -1 : 1;
    struct wnd *a = W(after);
    if (!a || a == desktop)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    return a->parent == w->parent ? 1 : -1;
}

EXPORT_TURN BOOL WINAPI SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    USER_TURN;
    struct wnd *w = W(h);
    if (!w || w == desktop)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    int ok = place_after(w, after, f);
    if (ok <= 0)
        return ok < 0;
    /* a window it activates goes to the top, wherever it is asked to */
    if (!(f & (SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW)) && w != active_w && !ISCHILD(w) &&
        after != HWND_TOPMOST && after != HWND_NOTOPMOST)
        after = HWND_TOP;
    if (!(f & (SWP_NOZORDER | SWP_NOOWNERZORDER)) && w->parent == desktop && (w->owner || w->owns))
        return place_group(w, after, x, y, cx, cy, f);
    struct place p;
    place_set(&p, h, after, x, y, cx, cy, f);
    place_all(&p, 1);
    return p.h && ((f & SWP_HIDEWINDOW) || W(h));
}

EXPORT_TURN BOOL WINAPI MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL repaint)
{
    USER_TURN;
    return SetWindowPos(h, NULL, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE | (repaint ? 0 : SWP_NOREDRAW));
}

EXPORT_TURN BOOL WINAPI BringWindowToTop(HWND h)
{
    USER_TURN;
    return SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

/* The batches between BeginDeferWindowPos and the end of EndDeferWindowPos.
 * A handle is looked up in the list: programs pass NULL and used ones. */
struct batch {
    struct batch *next;
    DWORD pid;
    int busy;                           /* EndDeferWindowPos is at it */
    int n, cap, guess;                  /* guess: how many the program said */
    struct place *p;
};
static struct batch *batches;

static struct batch *batch_of(HDWP d)
{
    for (struct batch *b = batches; b; b = b->next)
        if ((HDWP)b == d)
            return b->busy || b->pid != ME() ? NULL : b;
    return NULL;
}

PROCESS_END static void batch_free(struct batch *b)
{
    for (struct batch **pp = &batches; *pp; pp = &(*pp)->next)
        if (*pp == b) {
            *pp = b->next;
            break;
        }
    mem_free(b->p);
    mem_free(b);
}

/* process pid ended and may have left some */
PROCESS_END static void batches_end(DWORD pid)
{
    for (struct batch *b = batches, *next; b; b = next) {
        next = b->next;
        if (b->pid == pid)
            batch_free(b);
    }
}

EXPORT HDWP WINAPI BeginDeferWindowPos(int n)
{
    struct batch *b = mem_alloc(sizeof *b);
    if (!b)
        return NULL;
    b->pid = ME();
    b->guess = imin(imax(n, 1), 64);
    b->next = batches;
    batches = b;
    return (HDWP)b;
}

/* only notes it down; a window that is none ends the batch */
EXPORT HDWP WINAPI DeferWindowPos(HDWP d, HWND h, HWND a, int x, int y, int cx, int cy, UINT f)
{
    struct batch *b = batch_of(d);
    struct wnd *w = W(h);
    if (!b)
        return NULL;
    if (!w || w == desktop) {
        batch_free(b);
        return NULL;
    }
    if (b->n == b->cap && !more_room(&b->p, b->n, &b->cap, b->guess, sizeof *b->p)) {
        batch_free(b);
        return NULL;
    }
    place_set(&b->p[b->n++], h, a, x, y, cx, cy, f);
    return d;
}

EXPORT_TURN BOOL WINAPI EndDeferWindowPos(HDWP d)
{
    USER_TURN;
    struct batch *b = batch_of(d);
    if (!b)
        return FALSE;
    b->busy = 1;
    /* windows of different parents: Windows 98 SE moves none and says TRUE */
    struct wnd *parent = NULL, *w;
    int ok = 1;
    for (int i = 0; i < b->n; i++)
        if ((w = W(b->p[i].h)) != NULL) {
            if (parent && w->parent != parent)
                ok = 0;
            parent = w->parent;
        }
    if (ok)
        place_all(b->p, b->n);
    batch_free(b);
    return TRUE;
}
