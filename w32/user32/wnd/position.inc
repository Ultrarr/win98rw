/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* --------------------------------------------------------------- z-order */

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

static void repaint_whole(struct wnd *w);
static int owned_by(struct wnd *x, struct wnd *w)
{
    for (int n = 0; x && n < 32; n++, x = x->owner)
        if (x->owner == w)
            return 1;
    return 0;
}

/* Windows w owns stay above it: those now below it go just above it, in
 * the order they had. Returns 1 when one moved. */
static int raise_owned(struct wnd *w)
{
    if (w->parent != desktop)
        return 0;
    int moved = 0;
    for (int again = 1; again; ) {
        again = 0;
        struct wnd *below = NULL;
        for (struct wnd *x = w->next; x; x = x->next)
            if (owned_by(x, w))
                below = x;                  /* the lowest one first */
        if (!below)
            break;
        unlink_w(below);
        struct wnd **pp = &desktop->child;
        while (*pp && *pp != w)
            pp = &(*pp)->next;
        below->next = *pp;
        *pp = below;
        if (ISVIS(below))
            repaint_whole(below);
        moved = again = 1;
    }
    return moved;
}

/* A window made topmost (or not) takes the windows it owns along: they
 * would otherwise be left below it, out of reach of the mouse (Worms
 * Armageddon's menu dialog, owned by its topmost frame). Owned windows
 * are moved to the top of their new band; raise_owned then keeps them
 * above w. */
static void set_topmost(struct wnd *w, int on)
{
    if (on)
        w->exstyle |= WS_EX_TOPMOST;
    else
        w->exstyle &= ~WS_EX_TOPMOST;
    if (w->parent != desktop)
        return;
    for (int again = 1, n = 0; again && n < 64; n++) {
        again = 0;
        for (struct wnd *x = desktop->child; x; x = x->next)
            if (x != w && owned_by(x, w) && !(x->exstyle & WS_EX_TOPMOST) != !on) {
                if (on)
                    x->exstyle |= WS_EX_TOPMOST;
                else
                    x->exstyle &= ~WS_EX_TOPMOST;
                unlink_w(x);
                link_w(x, NULL, 0);
                again = 1;
                break;
            }
    }
}

static void move_children(struct wnd *w, int dx, int dy)
{
    for (struct wnd *c = w->child; c; c = c->next) {
        rc_off(&c->wr, dx, dy);
        rc_off(&c->cr, dx, dy);
        move_children(c, dx, dy);
    }
}

static void repaint_whole(struct wnd *w)
{
    w->need_nc = 1;
    invalidate(w, NULL, 1, 1);
    for (struct wnd *c = w->child; c; c = c->next)
        if (ISVIS(c))
            repaint_whole(c);
}

/* SetWindowPos that shows, moves or sizes a window of this thread draws
 * its frame and erases its background before it returns, the children's
 * too if it has WS_CLIPCHILDREN (WM_NCPAINT, WM_ERASEBKGND); WM_PAINT comes later, from the queue.
 * So does Windows (other threads' windows get it as WM_SYNCPAINT; not
 * with SWP_DEFERERASE), and programs draw into a window with GetDC right
 * after ShowWindow: InstallShield 5's full-screen wizard panel paints its
 * picture that way, and a later erase made it black. */
static void erase_now_x(struct wnd *w, int kids);
static void erase_now(struct wnd *w) { erase_now_x(w, 1); }
static void erase_one(struct wnd *w) { if (w != desktop) erase_now_x(w, 0); }
static void erase_now_x(struct wnd *w, int kids)
{
    if (!ISVIS(w) || w->iconic || w->tid != GetCurrentThreadId())
        return;
    HWND h = w->h;
    if (w->need_nc)
        nc_paint(w);
    if (!W(h))
        return;
    if (w->upd_erase && !rc_empty(&w->upd)) {
        RECT scr = w->upd;
        rc_off(&scr, w->cr.left, w->cr.top);
        HDC dc = dc_for(w, 1, &scr);
        if (w->owndc == dc)
            gdi_reset_dc(dc), dc_for(w, 1, &scr);
        w->upd_erase = 0;
        w->upd_erased = SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0) ? 1 : ERASE_REFUSED;
        if (dc != w->owndc)
            DeleteDC(dc);
        if (!W(h))
            return;
    }
    /* the children only under a parent that clips them: under one that
     * does not, they wait for the parent's WM_PAINT, which draws over
     * them and then has them paint again. Half-Life's menu buttons erase
     * with BeginPaint in WM_ERASEBKGND; erased this early, the button
     * was left valid and never got the WM_PAINT that draws its label. */
    if (kids && (w->style & WS_CLIPCHILDREN))
        for (struct wnd *c = w->child; c; c = c->next)
            erase_now(c);
}

/* WM_GETMINMAXINFO: a window with a sizing border, or an overlapped
 * one, keeps its size between the tracking limits it gives */
static void maximize(struct wnd *w, int show);
static int in_show;                     /* inside ShowWindow */
static int has_minmax(DWORD style) { return (style & WS_THICKFRAME) || !(style & (WS_POPUP | WS_CHILD)); }
static void minmax_default(MINMAXINFO *mm)
{
    memset(mm, 0, sizeof *mm);
    mm->ptMaxSize.x = GetSystemMetrics(SM_CXMAXIMIZED); mm->ptMaxSize.y = GetSystemMetrics(SM_CYMAXIMIZED);
    mm->ptMinTrackSize.x = GetSystemMetrics(SM_CXMINTRACK); mm->ptMinTrackSize.y = GetSystemMetrics(SM_CYMINTRACK);
    mm->ptMaxTrackSize.x = GetSystemMetrics(SM_CXMAXTRACK); mm->ptMaxTrackSize.y = GetSystemMetrics(SM_CYMAXTRACK);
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
    for (struct wnd *s = desktop->child; s; s = s->next)
        if (s != closing && ISVIS(s) && !(s->style & WS_DISABLED) && !s->iconic && !(s->exstyle & WS_EX_TOOLWINDOW))
            return s;
    return NULL;
}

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
    int px, py;                         /* with its parent's client area here */
    int moved, sized, zchanged, now_vis, hidden_pos;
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
    }
    UINT f = wp->flags;
    int px = p->px = w->parent->cr.left, py = p->py = w->parent->cr.top;
    /* WM_WINDOWPOSCHANGING had the caller's numbers; what is kept is the window's */
    if (f & SWP_NOMOVE) { wp->x = w->wr.left - px; wp->y = w->wr.top - py; }
    if (f & SWP_NOSIZE) { wp->cx = w->wr.right - w->wr.left; wp->cy = w->wr.bottom - w->wr.top; }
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
    p->moved = wp->x != old.left - px || wp->y != old.top - py;
    p->sized = wp->cx != old.right - old.left || wp->cy != old.bottom - old.top;
    RECT wr;
    rc_set(&wr, px + wp->x, py + wp->y, px + wp->x + wp->cx, py + wp->y + wp->cy);
    if (p->sized || (f & SWP_FRAMECHANGED)) {
        if (!client_for(w, &wr, &old, &oc, wp, &cr))
            return;
    } else                              /* only moved: the client area goes along */
        rc_off(&cr, wr.left - old.left, wr.top - old.top);
    p->client = (cr.right - cr.left == oc.right - oc.left && cr.bottom - cr.top == oc.bottom - oc.top ? 0x800 : 0) |
                (cr.left == oc.left && cr.top == oc.top ? 0x1000 : 0);
    p->wr = wr;
    p->cr = cr;
    p->after = wp->hwndInsertAfter;
    p->f = f;
    p->h = h;
}

/* its place in the Z order, shown or hidden, its rectangles; what that
 * uncovers has to be painted. Sends no messages. */
static void place_move(struct place *p)
{
    struct wnd *w = W(p->h);
    if (!w) {
        p->h = NULL;
        return;
    }
    UINT f = p->f;
    HWND after = p->after;
    RECT old = w->wr, oc = w->cr;
    int was_vis = visible_chain(w), zchanged = 0;
    if (!(f & SWP_NOZORDER)) {
        struct wnd *a = NULL;
        int bottom = 0;
        if (after == HWND_TOPMOST || after == HWND_NOTOPMOST)
            set_topmost(w, after == HWND_TOPMOST);
        else if (after == HWND_BOTTOM) bottom = 1;
        else if (after != HWND_TOP) a = W(after);
        if (!(a && a->parent != w->parent)) {
            struct wnd *first = w->parent->child, *next = w->next;
            for (struct wnd *s = first, *on = first; s; s = s->next) {
                if (s == w)
                    on = NULL;
                s->above = on != NULL;
            }
            unlink_w(w);
            link_w(w, a, bottom);
            zchanged = w->next != next;
            raise_owned(w);
        }
    }
    p->zchanged = zchanged;
    if (f & SWP_SHOWWINDOW) {
        w->style |= WS_VISIBLE;
        if (!in_show)               /* shown by SetWindowPos: no WM_SIZE later */
            w->need_size = 0;
    }
    if (f & SWP_HIDEWINDOW) w->style &= ~WS_VISIBLE;
    w->wr = p->wr;
    w->cr = p->cr;
    int dx = w->parent->cr.left - p->px, dy = w->parent->cr.top - p->py;
    if (dx | dy) {                      /* the parent moved since place_ask */
        rc_off(&w->wr, dx, dy);
        rc_off(&w->cr, dx, dy);
    }
    move_children(w, w->cr.left - oc.left, w->cr.top - oc.top);
    int placed = w->wr.left != old.left || w->wr.top != old.top || w->wr.right != old.right || w->wr.bottom != old.bottom;
    int now_vis = p->now_vis = visible_chain(w);
    if (!(f & SWP_NOREDRAW)) {
        if (was_vis && (placed || !now_vis || (f & SWP_FRAMECHANGED)))
            expose_under(w, &old, zchanged);
        if (now_vis && !was_vis && (w->exstyle & WS_EX_TRANSPARENT))
            expose_under(w, &w->wr, 0);         /* what it lets through paints first */
        if (now_vis && (placed || !was_vis || zchanged || (f & SWP_FRAMECHANGED)))
            repaint_whole(w);
        /* lowered: the windows that were under it and are above it now
         * show what it covered of them */
        if (zchanged && was_vis && now_vis) {
            int woken = 0;
            for (struct wnd *s = w->parent->child; s && s != w; s = s->next)
                if (!s->above) {
                    if (!woken++)
                        wake(0);
                    expose_w(s, &old);
                }
        }
    }
    if (f & SWP_FRAMECHANGED)
        w->need_nc = 1;
    vis_gen++;
}

/* the shell hears of it and it is activated: of a batch only the first
 * window that may be (*done) */
static void place_activate(struct place *p, int *done)
{
    HWND h = p->h;
    struct wnd *w;
    UINT f = p->f;
    if ((f & (SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_HIDEWINDOW)) == SWP_NOACTIVATE || !(w = W(h)))
        return;
    /* the shell hears of a new window before it hears that it is the
     * active one */
    if ((f & SWP_SHOWWINDOW) && p->now_vis && SHELL_TOP(w) && !w->shell) {
        w->shell = 1;
        shell_notify(HSHELL_WINDOWCREATED, h);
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
    /* shown: activated before WM_WINDOWPOSCHANGED; hidden: the next
     * window is activated after it (the order of Windows) */
    if ((f & SWP_SHOWWINDOW) && !(w->style & WS_CHILD)) {
        *done = 1;
        activate(w, 0);
    } else if ((w->style & WS_CHILD) && !(f & SWP_HIDEWINDOW)) {
        /* a child the call may activate hears of it (an MDI child becomes the active one) */
        *done = 1;
        SendMessageA(h, WM_CHILDACTIVATE, 0, 0);
    }
}

/* the frame and the background are drawn before WM_WINDOWPOSCHANGED */
static void place_erase(struct place *p)
{
    struct wnd *w;
    if ((p->f & (SWP_NOREDRAW | SWP_DEFERERASE)) || !(w = W(p->h)))
        return;
    if (w->style & WS_CHILD)
        /* a child: what it uncovered in its parent is erased now, the
         * child itself paints from its WM_PAINT (as in Windows). The first
         * child of a batch erases for all of them. */
        erase_one(w->parent);
    else if (p->now_vis && (p->moved || p->sized || (p->f & (SWP_SHOWWINDOW | SWP_FRAMECHANGED))))
        erase_now(w);
}

static void place_tell(struct place *p)
{
    HWND h = p->h;
    struct wnd *w = W(h);
    UINT f = p->f;
    if (!w)
        return;
    p->wp.flags = f | (p->moved ? 0 : SWP_NOMOVE) | (p->sized ? 0 : SWP_NOSIZE) | (p->zchanged ? 0 : SWP_NOZORDER) |
                  (p->hidden_pos ? SWP_NOREDRAW : 0) | p->client;
    /* nothing changed: no WM_WINDOWPOSCHANGED */
    if (p->moved || p->sized || p->zchanged || (f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_FRAMECHANGED)) ||
        p->client != (0x800 | 0x1000))
        SendMessageA(h, WM_WINDOWPOSCHANGED, 0, (LPARAM)&p->wp);
    if ((f & SWP_HIDEWINDOW) && (w = W(h)) != NULL && w == active_w)
        activate(activation_fallback(w), 0);
}

static void place_all(struct place *p, int n)
{
    int done = 0;
    for (int i = 0; i < n; i++)
        place_ask(&p[i]);
    for (int i = 0; i < n; i++)
        place_move(&p[i]);
    for (int i = 0; i < n; i++)
        place_activate(&p[i], &done);
    for (int i = 0; i < n; i++)
        place_erase(&p[i]);
    for (int i = 0; i < n; i++)
        place_tell(&p[i]);
}

static void place_set(struct place *p, HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    p->h = h;
    p->wp = (WINDOWPOS){ h, after, x, y, cx, cy, f };
}

EXPORT BOOL WINAPI SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)
        return FALSE;
    struct place p;
    place_set(&p, h, after, x, y, cx, cy, f);
    place_all(&p, 1);
    return p.h && ((f & SWP_HIDEWINDOW) || W(h));
}

EXPORT BOOL WINAPI MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL repaint)
{
    return SetWindowPos(h, NULL, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE | (repaint ? 0 : SWP_NOREDRAW));
}

EXPORT BOOL WINAPI BringWindowToTop(HWND h)
{
    return SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

/* The batches between BeginDeferWindowPos and the end of EndDeferWindowPos.
 * A handle is looked up in the list: programs pass NULL and used ones. */
struct batch {
    struct batch *next;
    DWORD pid;
    int busy, n, cap;                   /* busy: EndDeferWindowPos is at it */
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
    if (b->p)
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
    b->cap = n < 1 ? 1 : n > 64 ? 64 : n;       /* grows: the number is a guess */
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
    if (!b->p || b->n == b->cap) {
        int cap = b->p ? b->cap * 2 : b->cap;
        struct place *p = mem_alloc_raw((unsigned)cap * sizeof *p);
        if (!p) {
            batch_free(b);
            return NULL;
        }
        if (b->p) {
            memcpy(p, b->p, (unsigned)b->n * sizeof *p);
            mem_free(b->p);
        }
        b->p = p;
        b->cap = cap;
    }
    place_set(&b->p[b->n++], h, a, x, y, cx, cy, f);
    return d;
}

EXPORT BOOL WINAPI EndDeferWindowPos(HDWP d)
{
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
