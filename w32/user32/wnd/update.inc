/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c: update regions. A window's region is kept in screen
 * coordinates, may take in its frame and more, and goes along when the
 * window moves. What it says after each call was read off Windows 98 SE
 * (docs/testing/win32.md, "What is painted when"). */

/* cut out of the windows under it and of a WS_CLIPCHILDREN parent: not
 * with WS_EX_TRANSPARENT, whose window draws on what they painted (Age of
 * Empires' setup has buttons without a picture of their own) */
static int covers(struct wnd *w) { return ISVIS(w) && !(w->exstyle & WS_EX_TRANSPARENT); }

static const RECT *upd_rects(const struct wnd *w) { return w->upd.n > 1 ? w->upd.r : &w->upd.box; }

static void upd_get(const struct wnd *w, struct rl *l)
{
    l->n = w->upd.n;
    memcpy(l->r, upd_rects(w), (unsigned)l->n * sizeof(RECT));
}

static void upd_clear(struct wnd *w)
{
    w->upd.n = 0;
    w->upd.whole = w->upd.tight = 0;
}

static int rc_covers(const RECT *a, const RECT *b)
{
    return a->left <= b->left && a->top <= b->top && a->right >= b->right && a->bottom >= b->bottom;
}

/* how far a child of p can be seen, whatever lies on it */
static RECT reach_in(const struct wnd *p)
{
    RECT r = p->cr;
    for (; p->parent; p = p->parent)
        if (!rc_and(&r, &r, &p->parent->cr))
            rc_set(&r, 0, 0, 0, 0);
    return r;
}

static void upd_set_whole(struct wnd *w)
{
    w->upd.n = 1;
    w->upd.box = w->wr;
    w->upd.whole = 1;
}

static void upd_set(struct wnd *w, const struct rl *l)
{
    RECT box;
    int n = l->n;
    if (n > 1 && w->upd.cap < n) {
        int cap = (n + 7) & ~7;
        RECT *r = mem_alloc_raw((unsigned)cap * sizeof *r);
        if (r) {
            mem_free(w->upd.r);
            w->upd.r = r;
            w->upd.cap = (short)cap;
        } else {
            rl_box(l, &box);
            l = NULL;
            n = 1;
        }
    }
    w->upd.whole = 0;
    w->upd.n = (short)n;
    if (n <= RL_MAX / 2)
        w->upd.tight = 0;
    if (n > 1)
        memcpy(w->upd.r, l->r, (unsigned)n * sizeof(RECT));
    else if (n)
        w->upd.box = l ? l->r[0] : box;
}

void upd_window_gone(struct wnd *w)
{
    mem_free(w->upd.r);
    w->upd.r = NULL;
    w->upd.cap = w->upd.n = 0;
}

/* do the rectangles, none of them on another, cover all of it? */
static int rl_covers(const struct rl *l, const RECT *all)
{
    RECT x;
    int left = rc_w(all) * rc_h(all);
    for (int i = 0; i < l->n; i++)
        if (rc_and(&x, all, &l->r[i]))
            left -= rc_w(&x) * rc_h(&x);
    return left <= 0;
}

/* A region (screen coordinates) becomes invalid in w and, unless w has
 * WS_CLIPCHILDREN, in its children. These always hear WM_NCPAINT and
 * WM_ERASEBKGND for it; w only as asked. */
enum {
    INV_ERASE = 1, INV_NC = 2, INV_INTERNAL = 4,
    INV_ALL = 8,                        /* the children also under WS_CLIPCHILDREN */
    INV_ALONE = 16,                     /* no children */
    INV_CUT = 32                        /* a parent with WS_CLIPCHILDREN shares it out: what a child with
                                         * WS_CLIPSIBLINGS takes is not for those under it, nor for the parent */
};
#define INV_EXPOSE (INV_ERASE | INV_ALL | INV_CUT)

/* Fewer rectangles for a little more of w: two of the same height, or
 * width, with less than their own size between them become one, unless a
 * child or a part of another rectangle would come into it. The rest of a
 * grid of controls that moved is such a row for each line of it. */
static void __attribute__((noinline)) upd_loosen(const struct wnd *w, struct rl *l)
{
    for (int i = 0; i < l->n; i++)
        for (int j = i + 1; j < l->n; j++) {
            const RECT *a = &l->r[i], *b = &l->r[j];
            RECT box;
            int gap, size;
            if (a->top == b->top && a->bottom == b->bottom) {
                gap = a->left < b->left ? b->left - a->right : a->left - b->right;
                size = rc_w(a) < rc_w(b) ? rc_w(a) : rc_w(b);
            } else if (a->left == b->left && a->right == b->right) {
                gap = a->top < b->top ? b->top - a->bottom : a->top - b->bottom;
                size = rc_h(a) < rc_h(b) ? rc_h(a) : rc_h(b);
            } else
                continue;
            if (gap >= size)
                continue;
            rc_union(&box, a, b);
            int k = 0;
            while (k < l->n && (k == i || k == j || !rc_meet(&box, &l->r[k])))
                k++;
            const struct wnd *c = w->child;
            while (c && !(ISVIS(c) && rc_meet(&box, &c->wr)))
                c = c->next;
            if (k < l->n || c)
                continue;
            l->r[i] = box;
            l->r[j] = l->r[--l->n];
            j = i;
        }
}

static void inv_walk(struct wnd *w, const struct rl *r, const RECT *reach, int f);

/* There were too many rectangles for a list since rl_lost was lost: the last
 * one in l has grown. A parent that does not clip its children will draw
 * over those in it. */
static void __attribute__((noinline)) upd_grown(struct wnd *w, unsigned lost, const RECT *last)
{
    if (rl_lost == lost || (w->style & WS_CLIPCHILDREN) || w == desktop || w->iconic)
        return;
    RECT in = reach_in(w), x;
    for (struct wnd *c = w->child; c; c = c->next)
        if (ISVIS(c) && rc_and(&x, last, &c->wr) && rc_and(&x, &x, &in)) {
            struct rl l;
            rl_set(&l, &x);
            inv_walk(c, &l, &in, INV_EXPOSE | INV_NC);
        }
}

static void __attribute__((noinline)) upd_union(struct wnd *w, const struct rl *l, const RECT *all)
{
    struct rl u, few;
    int first = w->upd.n;
    unsigned lost = rl_lost;
    upd_get(w, &u);
    if (u.n + l->n > RL_MAX && !w->upd.tight) {
        upd_loosen(w, &u);
        w->upd.tight = u.n > first - first / 4;     /* it takes long: not each time for nothing */
        rl_copy(&few, l);
        upd_loosen(w, &few);
        l = &few;
        first = u.n;
    }
    rl_add(&u, l);
    RECT last = u.r[RL_MAX - 1];
    rl_merge(&u, first);
    if (rl_covers(&u, all))
        upd_set_whole(w);
    else
        upd_set(w, &u);
    upd_grown(w, lost, &last);
}

/* reach: reach_in(the parent). All of the client area that can be seen
 * stands for the whole window. */
static void upd_add(struct wnd *w, const struct rl *l, const RECT *reach)
{
    RECT all;
    if (w->upd.whole || !rc_and(&all, &w->wr, reach))
        return;
    rc_and(&all, &all, &w->cr);
    if (l->n && rl_covers(l, &all)) {
        upd_set_whole(w);
        return;
    }
    if (!w->upd.n || (l->n == 1 && w->upd.n == 1 && rc_covers(&l->r[0], &w->upd.box)))
        upd_set(w, l);
    else if (l->n != 1 || w->upd.n != 1 || !rc_covers(&w->upd.box, &l->r[0]))
        upd_union(w, l, &all);
}

static void __attribute__((noinline)) upd_sub(struct wnd *w, const struct rl *l)
{
    if (!w->upd.n)
        return;
    struct rl u;
    upd_get(w, &u);
    for (int i = 0; i < l->n; i++)
        rl_sub(&u, &l->r[i]);
    if (u.n == w->upd.n && !memcmp(u.r, upd_rects(w), (unsigned)u.n * sizeof(RECT)))
        return;
    upd_set(w, &u);
}

/* w moved: the region of what is on it goes along */
static void upd_shift(struct wnd *w, int dx, int dy)
{
    if (!w->upd.n)
        return;
    rc_off(&w->upd.box, dx, dy);
    if (w->upd.n > 1)
        for (int i = 0; i < w->upd.n; i++)
            rc_off(&w->upd.r[i], dx, dy);
}

/* what of it can be seen of the client area, in client coordinates (part) */
static void upd_client(const struct wnd *w, struct rl *part, RECT *box)
{
    RECT in = reach_in(w);
    if (w->upd.n == 1) {
        RECT x;
        if (!rc_and(&x, &w->upd.box, &in))
            rc_set(&x, 0, 0, 0, 0);
        else
            rc_off(&x, -w->cr.left, -w->cr.top);
        if (part)
            rl_set(part, &x);
        if (box)
            *box = x;
        return;
    }
    struct rl u;
    upd_get(w, &u);
    rl_and(&u, &in);
    rl_off(&u, -w->cr.left, -w->cr.top);
    if (part)
        rl_copy(part, &u);
    if (box) {
        rc_set(box, 0, 0, 0, 0);
        if (u.n)
            rl_box(&u, box);
    }
}

static int upd_meets(const struct wnd *w, const RECT *r)
{
    const RECT *u = upd_rects(w);
    for (int i = 0; i < w->upd.n; i++)
        if (rc_meet(&u[i], r))
            return 1;
    return 0;
}

/* After the last client pixels are validated a frame can wait for the
 * next paint. A changed decoration also needs a new frame then. */
enum { NC_NOW = 1, NC_WITH_PAINT };

static int upd_pending(const struct wnd *w) { return w->upd.n || w->upd.internal; }

static int rl_meets(const struct rl *l, const RECT *r)
{
    for (int i = 0; i < l->n; i++)
        if (rc_meet(&l->r[i], r))
            return 1;
    return 0;
}

static void inv_self(struct wnd *w, const struct rl *r, const RECT *reach, int f)
{
    if (r->n)
        upd_add(w, r, reach);
    if (f & INV_ERASE)
        w->upd_erase = 1;
    if (f & INV_NC)
        w->need_nc = NC_NOW;
    if (f & INV_INTERNAL)
        w->upd.internal = 1;
    wake(w->tid);                       /* it has painting to do */
    qs_mark(w->tid, QS_PAINT);
}

static void __attribute__((noinline)) inv_share(struct wnd *w, const struct rl *r, const RECT *reach, int f)
{
    struct rl left;
    RECT in, x, box;
    rl_copy(&left, r);
    rl_box(r, &box);
    int any = rc_and(&in, reach, &w->cr) && rc_and(&box, &box, &in);
    for (struct wnd *c = w->child; c && left.n && any; c = c->next)
        if (rc_meet(&box, &c->wr) && ISVIS(c) && rc_and(&x, &in, &c->wr) && rl_meets(&left, &x)) {
            inv_walk(c, &left, &in, f | INV_ERASE | INV_NC);
            if (covers(c) && (w == desktop || (c->style & WS_CLIPSIBLINGS)))
                rl_sub(&left, w == desktop ? &c->wr : &x);     /* the frame of w stays w's */
        }
    if (left.n)
        inv_self(w, &left, reach, f);
}

/* reach: reach_in(the parent) */
static void inv_walk(struct wnd *w, const struct rl *r, const RECT *reach, int f)
{
    RECT in, x;
    int clips = (w->style & WS_CLIPCHILDREN) != 0;
    if (clips && (f & INV_CUT) && w->child && !w->iconic) {
        inv_share(w, r, reach, f);
        return;
    }
    inv_self(w, r, reach, f);
    if (!w->child || w->iconic || (f & INV_ALONE) || (clips && !(f & INV_ALL)) || !rc_and(&in, reach, &w->cr))
        return;
    for (struct wnd *c = w->child; c; c = c->next)
        if (ISVIS(c) && rc_and(&x, &in, &c->wr) && rl_meets(r, &x))
            inv_walk(c, r, &in, f | INV_NC | (r->n && !(f & INV_INTERNAL) ? INV_ERASE : 0));
}

/* r (screen coordinates) becomes invalid in w and what is in it */
static void inv_raw(struct wnd *w, const struct rl *r, int f)
{
    RECT reach = reach_in(w->parent ? w->parent : w);
    inv_walk(w, r, &reach, f);
}

/* the same, and the pictures of it under other windows are out of date */
static void inv_in(struct wnd *w, const struct rl *r, int f)
{
    saves_above_list(w, r);
    inv_raw(w, r, f);
}

/* a region that is all of w's client area, or r of it, or rgn (client
 * coordinates); frame: the frame counts too. 0: nothing of it is in w */
static int inv_region(struct wnd *w, const RECT *r, HRGN rgn, int frame, struct rl *out)
{
    const RECT *in = frame ? &w->wr : &w->cr;
    if (rgn) {
        out->n = gdi_rgn_rects(rgn, out->r, RL_MAX);
        if (out->n > RL_MAX) {
            out->n = 1;
            GetRgnBox(rgn, &out->r[0]);
        }
        if (out->n <= 0)
            return 0;
    } else if (r) {
        rl_set(out, r);
    } else {
        rl_set(out, in);
        return out->n;
    }
    rl_off(out, w->cr.left, w->cr.top);
    rl_and(out, in);
    return out->n;
}

/* for USER32's own controls: r in client coordinates */
void invalidate(struct wnd *w, const RECT *r, int erase, int children)
{
    struct rl l;
    if (visible_chain(w) && inv_region(w, r, NULL, 0, &l))
        inv_in(w, &l, (erase ? INV_ERASE : 0) | (children ? INV_ALL : 0));
}

/* r is drawn. NULL: all of w, and of its children the client areas (the
 * frames stay to be drawn: Windows 98 SE) */
static void validate(struct wnd *w, const struct rl *r, int f, int top)
{
    if (r) {
        int had = w->upd.n;
        upd_sub(w, r);
        if (had && !w->upd.n && w->need_nc)
            w->need_nc = top ? NC_WITH_PAINT : 0;
    } else if (top)
        upd_clear(w);
    else {
        struct rl c;
        rl_set(&c, &w->cr);
        upd_sub(w, &c);
    }
    /* Once the frame was painted, validating the last client pixels
     * stops WM_PAINT, even for an invalidation extending into the frame. */
    if (!w->need_nc && w->upd.n && !upd_meets(w, &w->cr))
        upd_clear(w);
    if (!w->upd.n)
        w->upd_erase = 0;               /* a frame that waits to be drawn still is */
    if (w->iconic || (f & INV_ALONE) || ((w->style & WS_CLIPCHILDREN) && !(f & INV_ALL)))
        return;
    for (struct wnd *c = w->child; c; c = c->next)
        if (ISVIS(c))
            validate(c, r, f, 0);
}

/* the screen area to repaint everywhere */
void expose(const RECT *r)
{
    struct rl l;
    rl_set(&l, r);
    if (desktop && l.n)
        inv_in(desktop, &l, INV_EXPOSE);
}

/* w no longer covers r (it was hidden), or shows it now: its parent, and
 * what lies there with it, repaint. The pictures under other windows are
 * the caller's to see to. */
static void expose_at(struct wnd *w, const struct rl *l)
{
    struct wnd *p = w->parent ? w->parent : desktop;
    if (l->n && visible_chain(p) && !p->iconic)
        inv_raw(p, l, INV_EXPOSE);
}

/* the region goes into HRGN h; what CombineRgn says of it */
static int rl_to_rgn(const struct rl *l, HRGN h)
{
    int kind = NULLREGION;
    if (l->n <= 1) {
        RECT x = { 0, 0, 0, 0 };
        if (l->n)
            x = l->r[0];
        if (!SetRectRgn(h, x.left, x.top, x.right, x.bottom))
            return ERROR;
        return l->n ? SIMPLEREGION : NULLREGION;
    }
    HRGN one = CreateRectRgn(0, 0, 0, 0);
    SetRectRgn(h, 0, 0, 0, 0);
    for (int i = 0; i < l->n; i++) {
        SetRectRgn(one, l->r[i].left, l->r[i].top, l->r[i].right, l->r[i].bottom);
        kind = CombineRgn(h, h, one, RGN_OR);
    }
    DeleteObject(one);
    return kind;
}
