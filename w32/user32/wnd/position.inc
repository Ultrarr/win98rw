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

/* after: NULL = top (below the topmost windows unless w is topmost), HWND_BOTTOM */
static void link_w(struct wnd *w, struct wnd *after, int bottom)
{
    vis_gen++;
    struct wnd **pp = &w->parent->child;
    if (bottom) {
        while (*pp) pp = &(*pp)->next;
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
        w->upd_erased = SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0) != 0;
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
 * taskbar before the application shows its main window. */
static struct wnd *activation_fallback(struct wnd *closing)
{
    for (struct wnd *s = desktop->child; s; s = s->next)
        if (s != closing && ISVIS(s) && !s->iconic && !(s->exstyle & WS_EX_TOOLWINDOW))
            return s;
    return NULL;
}

EXPORT BOOL WINAPI SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)
        return FALSE;
    WINDOWPOS wp = { h, after, x, y, cx, cy, f };
    RECT pr = w->parent->cr;            /* parent client, screen */
    /* the window may change the position, the size and the flags */
    if (!(f & SWP_NOSENDCHANGING)) {
        SendMessageA(h, WM_WINDOWPOSCHANGING, 0, (LPARAM)&wp);
        if (!(w = W(h)))
            return FALSE;
        f = wp.flags;
        after = wp.hwndInsertAfter;
    }
    /* WM_WINDOWPOSCHANGING had the caller's numbers; what is kept is the window's */
    if (f & SWP_NOMOVE) { wp.x = w->wr.left - pr.left; wp.y = w->wr.top - pr.top; }
    if (f & SWP_NOSIZE) { wp.cx = w->wr.right - w->wr.left; wp.cy = w->wr.bottom - w->wr.top; }
    /* nothing to draw: the parent is hidden, or the window is and stays so */
    int hidden_pos = (w->parent != desktop && !visible_chain(w->parent)) ||
                     (!(w->style & WS_VISIBLE) && !(f & SWP_SHOWWINDOW));
    /* showing a shown window, hiding a hidden one, changes nothing */
    if ((f & SWP_SHOWWINDOW) && (w->style & WS_VISIBLE))
        f &= ~SWP_SHOWWINDOW;
    if ((f & SWP_HIDEWINDOW) && !(w->style & WS_VISIBLE))
        f &= ~SWP_HIDEWINDOW;
    if (wp.cx < 0) wp.cx = 0;
    if (wp.cy < 0) wp.cy = 0;
    RECT old = w->wr;
    int was_vis = visible_chain(w);
    int moved = wp.x != old.left - pr.left || wp.y != old.top - pr.top;
    int sized = wp.cx != old.right - old.left || wp.cy != old.bottom - old.top;
    int zchanged = 0;
    if (!(f & SWP_NOZORDER)) {
        struct wnd *a = NULL;
        int bottom = 0;
        if (after == HWND_TOPMOST || after == HWND_NOTOPMOST)
            set_topmost(w, after == HWND_TOPMOST);
        else if (after == HWND_BOTTOM) bottom = 1;
        else if (after != HWND_TOP) a = W(after);
        if (!(a && a->parent != w->parent)) {
            struct wnd *first = w->parent->child;
            for (struct wnd *s = first, *on = first; s; s = s->next) {
                if (s == w)
                    on = NULL;
                s->above = on != NULL;
            }
            unlink_w(w);
            link_w(w, a, bottom);
            zchanged = first != w->parent->child || bottom || a;
            raise_owned(w);
        }
    }
    if (f & SWP_SHOWWINDOW) {
        w->style |= WS_VISIBLE;
        if (!in_show)               /* shown by SetWindowPos: no WM_SIZE later */
            w->need_size = 0;
    }
    if (f & SWP_HIDEWINDOW) w->style &= ~WS_VISIBLE;
    rc_set(&w->wr, pr.left + wp.x, pr.top + wp.y, pr.left + wp.x + wp.cx, pr.top + wp.y + wp.cy);
    RECT oc = w->cr;
    if (sized || (f & SWP_FRAMECHANGED))
        calc_client(w, &old, &oc, &wp);
    else                                /* only moved: the client area goes along */
        rc_off(&w->cr, w->wr.left - old.left, w->wr.top - old.top);
    if (!W(h))
        return FALSE;
    move_children(w, w->cr.left - oc.left, w->cr.top - oc.top);
    int now_vis = visible_chain(w);
    if (!(f & SWP_NOREDRAW)) {
        if (was_vis && (moved || sized || !now_vis || (f & SWP_FRAMECHANGED)))
            expose_under(w, &old, zchanged);
        if (now_vis && (moved || sized || !was_vis || zchanged || (f & SWP_FRAMECHANGED)))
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
    /* the shell hears of a new window before it hears that it is the
     * active one */
    if ((f & SWP_SHOWWINDOW) && now_vis && SHELL_TOP(w) && !w->shell) {
        w->shell = 1;
        shell_notify(HSHELL_WINDOWCREATED, h);
        if (!(w = W(h)))
            return FALSE;
    }
    /* hidden, it loses its taskbar button (Windows 98 SE, TASKPROBE) */
    if ((f & SWP_HIDEWINDOW) && w->shell) {
        w->shell = 0;
        shell_notify(HSHELL_WINDOWDESTROYED, h);
    }
    /* shown: activated before WM_WINDOWPOSCHANGED; hidden: the next
     * window is activated after it (the order of Windows) */
    if ((f & SWP_SHOWWINDOW) && !(f & SWP_NOACTIVATE) && !(w->style & WS_CHILD)) {
        activate(w, 0);
        if (!(w = W(h)))
            return FALSE;
    }
    /* a child the call may activate hears of it (an MDI child becomes the active one) */
    if ((w->style & WS_CHILD) && !(f & (SWP_NOACTIVATE | SWP_HIDEWINDOW))) {
        SendMessageA(h, WM_CHILDACTIVATE, 0, 0);
        if (!(w = W(h)))
            return FALSE;
    }
    vis_gen++;
    /* the frame and the background are drawn before WM_WINDOWPOSCHANGED */
    if (!(f & (SWP_NOREDRAW | SWP_DEFERERASE)) && (w->style & WS_CHILD)) {
        /* a child: what it uncovered in its parent is erased now, the
         * child itself paints from its WM_PAINT (as in Windows) */
        erase_one(w->parent);
        if (!(w = W(h)))
            return FALSE;
    } else if (!(f & (SWP_NOREDRAW | SWP_DEFERERASE)) && now_vis && (moved || sized || !was_vis || (f & SWP_FRAMECHANGED))) {
        erase_now(w);
        if (!(w = W(h)))
            return FALSE;
    }
    /* SWP_NOCLIENTSIZE, SWP_NOCLIENTMOVE: the client area kept its size, its place */
    wp.flags = f | (moved ? 0 : SWP_NOMOVE) | (sized ? 0 : SWP_NOSIZE) | (hidden_pos ? SWP_NOREDRAW : 0) |
               (w->cr.right - w->cr.left == oc.right - oc.left && w->cr.bottom - w->cr.top == oc.bottom - oc.top ? 0x800 : 0) |
               (w->cr.left == oc.left && w->cr.top == oc.top ? 0x1000 : 0);
    /* nothing changed: no WM_WINDOWPOSCHANGED */
    if (moved || sized || zchanged || (f & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_FRAMECHANGED)) ||
        !(wp.flags & 0x800) || !(wp.flags & 0x1000))
        SendMessageA(h, WM_WINDOWPOSCHANGED, 0, (LPARAM)&wp);
    if ((f & SWP_HIDEWINDOW) && (w = W(h)) != NULL && w == active_w)
        activate(activation_fallback(w), 0);
    return TRUE;
}

EXPORT BOOL WINAPI MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL repaint)
{
    return SetWindowPos(h, NULL, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE | (repaint ? 0 : SWP_NOREDRAW));
}

EXPORT BOOL WINAPI BringWindowToTop(HWND h)
{
    return SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

EXPORT HDWP WINAPI BeginDeferWindowPos(int n) { return (HDWP)1; }
EXPORT HDWP WINAPI DeferWindowPos(HDWP d, HWND h, HWND a, int x, int y, int cx, int cy, UINT f)
{
    SetWindowPos(h, a, x, y, cx, cy, f);
    return d;
}
EXPORT BOOL WINAPI EndDeferWindowPos(HDWP d) { return TRUE; }
