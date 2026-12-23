/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ---------------------------------------------------- create and destroy */

static int cascade;

EXPORT HWND WINAPI CreateWindowExA(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy,
                                   HWND hparent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    HWND made;
    if ((ex & WS_EX_MDICHILD) && mdi_create_ex(ex, cname, title, style, x, y, cx, cy, hparent, inst, param, &made))
        return made;
    return create_window(ex, cname, title, style, x, y, cx, cy, hparent, menu, inst, param);
}

HWND create_window(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy, HWND hparent,
                   HMENU menu, HINSTANCE inst, LPVOID param)
{
    wnd_init();
    if (USER_WAITS() && !IS_INTRESOURCE(title) && (style & WS_VISIBLE) && (style & WS_CAPTION) == WS_CAPTION)
        gdi_text_ahead(NULL, title, (int)strlen(title));    /* drawn below, where others may not run */
    /* the class of the window's module first; a program that names another
     * instance still gets its own class of that name, as before */
    struct cls *c = cls_find_inst(cname, inst);
    if (!c || (c->builtin && cls_find(cname) != c))
        c = cls_find(cname);
    if (!c) {
        /* on the debug console: which class a program expected */
        if (IS_INTRESOURCE(cname))
            dbgout("user32: no window class #%x\n", (unsigned)(UINT_PTR)cname);
        else
            dbgout("user32: no window class \"%s\"\n", cname);
        SetLastError(ERROR_CANNOT_FIND_WND_CLASS);
        return NULL;
    }
    struct wnd *parent = desktop, *owner = NULL;
    if (hparent && hparent != HWND_DESKTOP) {
        struct wnd *p = W(hparent);
        if (!p) {
            SetLastError(ERROR_INVALID_WINDOW_HANDLE);
            return NULL;
        }
        if (style & WS_CHILD)
            parent = p;
        else {
            owner = p;
            while (owner->style & WS_CHILD)
                owner = owner->parent;
        }
    } else if (style & WS_CHILD) {
        SetLastError(ERROR_TLW_WITH_WSCHILD);
        return NULL;
    }
    u32 i = 1;
    while (i < wn_tab.cap && wins[i])
        i++;
    if (i == wn_tab.cap && !dyntab_grow(&wn_tab, i + 1)) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    struct wnd *w = mem_alloc(sizeof *w);
    if (!w)
        return NULL;
    wnd_set_text(w, NULL);
    w->nextra = c->wc.cbWndExtra;
    if (w->nextra)
        w->extra = mem_alloc((unsigned)w->nextra);
    wins[i] = w;
    if ((int)i >= wins_top)
        wins_top = (int)i + 1;
    w->h = I2H(i);
    w->cls = c;
    w->pid = ME();
    w->tid = MET();
    /* what WM_NCCREATE and WM_CREATE are told: the style asked for */
    DWORD cs_style = style, cs_ex = edge_ex(style | WS_POPUP, ex);
    if (!(style & (WS_CHILD | WS_POPUP)))
        style |= WS_CAPTION | WS_CLIPSIBLINGS;  /* overlapped windows always have a caption */
    if (!(style & WS_CHILD))
        style |= WS_CLIPSIBLINGS;
    ex = edge_ex(style, ex);
    if (style & WS_CHILD)
        ex &= ~WS_EX_TOPMOST;
    else if (owner && (owner->exstyle & WS_EX_TOPMOST))
        ex |= WS_EX_TOPMOST;            /* a topmost window's owned windows are topmost too */
    w->style = style & ~WS_VISIBLE;
    w->exstyle = ex;
    w->parent = parent;
    w->owner = owner;
    w->proc = c->wc.lpfnWndProc;
    w->inst = inst;
    /* a top-level window without a menu of its own gets its class's */
    if (!menu && !(style & WS_CHILD) && c->wc.lpszMenuName)
        menu = LoadMenuA(c->wc.hInstance ? c->wc.hInstance : inst, c->wc.lpszMenuName);
    w->menu = menu;
    if (title && !IS_INTRESOURCE(title))
        wnd_set_text(w, title);
    int show = SW_SHOW;
    DWORD su[2];
    if (style & WS_POPUP) {
        /* no default place or size, as on Windows 98 */
        if (x == (int)CW_USEDEFAULT) x = y = 0;
        if (cx == (int)CW_USEDEFAULT) cx = cy = 0;
    } else if (!(style & WS_CHILD)) {
        if (x == (int)CW_USEDEFAULT) {
            /* with a default place y says how to show a WS_VISIBLE window
             * (CreateWindow in the SDK); 0 leaves it hidden */
            if (y != (int)CW_USEDEFAULT) show = y;
            /* the place and the size the program was started with go to the
             * first window that asks for a default one, each once */
            if (k32_start_use(STARTF_USEPOSITION, su)) {
                x = (int)su[0];
                y = (int)su[1];
            } else {
                x = 16 + (cascade % 8) * 24;
                y = 16 + (cascade % 8) * 24;
                cascade++;
            }
        }
        if (cx == (int)CW_USEDEFAULT && k32_start_use(STARTF_USESIZE, su)) {
            cx = (int)su[0];
            cy = (int)su[1];
        } else if (cx == (int)CW_USEDEFAULT) {
            cx = scr_w * 3 / 4;
            cy = scr_h * 3 / 4;
        }
    } else {
        if (x == (int)CW_USEDEFAULT) x = y = 0;
        if (cx == (int)CW_USEDEFAULT) cx = cy = 0;
    }
    RECT pr = parent->cr;
    rc_set(&w->wr, pr.left + x, pr.top + y, pr.left + x + cx, pr.top + y + cy);
    nc_metrics(w, &w->cr);
    link_w(w, NULL, (style & WS_CHILD) != 0);    /* children: creation order = tab order */
    CREATESTRUCTA cs = { param, inst, menu, hparent, cy, cx, y, x, (LONG)cs_style, title, cname, cs_ex };
    CBT_CREATEWNDA cbt = { &cs, HWND_TOP };
    if (hooks_cbt(HCBT_CREATEWND, (WPARAM)w->h, (LPARAM)&cbt)) {
        DestroyWindow(w->h);
        return NULL;
    }
    if (!W(w->h))
        return NULL;
    /* a sizable or overlapped window's size keeps within its tracking limits */
    if (has_minmax(style)) {
        MINMAXINFO mm;
        minmax_default(&mm);
        SendMessageA(w->h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
        if (!W(w->h))
            return NULL;
        minmax_clamp(&mm, &cx, &cy);
        w->wr.right = w->wr.left + cx;
        w->wr.bottom = w->wr.top + cy;
        cs.cx = cx;
        cs.cy = cy;
    }
    if (!SendMessageA(w->h, WM_NCCREATE, 0, (LPARAM)&cs)) {
        DestroyWindow(w->h);
        return NULL;
    }
    calc_client(w);
    if (!W(w->h))
        return NULL;
    if (SendMessageA(w->h, WM_CREATE, 0, (LPARAM)&cs) == -1) {
        DestroyWindow(w->h);
        return NULL;
    }
    if (!W(w->h))
        return NULL;
    w->created = 1;
    /* children and popups hear their size and place now, an overlapped
     * window when it is first shown (as in Windows) */
    if (style & (WS_CHILD | WS_POPUP)) {
        SendMessageA(w->h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
        SendMessageA(w->h, WM_MOVE, 0, MAKELPARAM(w->cr.left - pr.left, w->cr.top - pr.top));
    } else
        w->need_size = 1;
    /* WS_MAXIMIZE: maximized here, then shown (as Windows does) */
    if ((style & WS_MAXIMIZE) && !(style & WS_MINIMIZE)) {
        HWND h0 = w->h;
        w->style &= ~WS_MAXIMIZE;
        if (!hooks_cbt(HCBT_MINMAX, (WPARAM)h0, SW_MAXIMIZE) && W(h0))
            maximize(w, 0);
        if (!(w = W(h0)))
            return NULL;
        style &= ~WS_MAXIMIZE;
    }
    if ((style & WS_CHILD) && !(ex & WS_EX_NOPARENTNOTIFY) && parent != desktop)
        SendMessageA(parent->h, WM_PARENTNOTIFY, MAKEWPARAM(WM_CREATE, (u32)menu), (LPARAM)w->h);
    if (style & WS_VISIBLE)
        ShowWindow(w->h, (style & WS_MINIMIZE) ? SW_SHOWMINIMIZED : show);
    return w->h;
}

/* the window text, any length (NULL or "": none) */
static char no_text[1];
void wnd_set_text(struct wnd *w, const char *s)
{
    unsigned n = s ? strlen(s) : 0;
    char *t = no_text;
    if (n) {
        t = mem_alloc(n + 1);
        memcpy(t, s, n + 1);
    }
    if (w->text && w->text != no_text)
        mem_free(w->text);
    w->text = t;
}

static void destroy_tree(struct wnd *w)
{
    w->destroying = 1;
    clip_window_gone(w->h);
    dde_window_gone(w->h);
    SendMessageA(w->h, WM_DESTROY, 0, 0);
    while (w->child) {
        struct wnd *c = w->child;
        destroy_tree(c);
    }
    SendMessageA(w->h, WM_NCDESTROY, 0, 0);
    menu_window_gone(w);
    rgn_window_gone(w->h);
    kill_timers(w->h);
    if (focus_w == w) focus_w = NULL;
    if (capture_w == w) capture_w = NULL;
    if (active_w == w) active_w = NULL;
    if (shell_w == w) shell_w = NULL;
    unlink_w(w);
    if (w->owndc)
        DeleteDC(w->owndc);
    w->destroying = 2;
    wins[H2I(w->h)] = NULL;
    queue_window_gone(w->h);
    wnd_set_text(w, NULL);
    mem_free(w->props);
    mem_free(w->extra);
    mem_free(w);
}

static BOOL destroy_window(HWND h);

/* only the thread that made a window destroys it, as in Windows */
EXPORT BOOL WINAPI DestroyWindow(HWND h)
{
    struct wnd *w = W(h);
    if (w && w->tid && w->tid != MET()) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return destroy_window(h);
}

static BOOL destroy_window(HWND h)
{
    struct wnd *w = W(h);
    if (!w || w == desktop || w->destroying)
        return FALSE;
    if (hooks_cbt(HCBT_DESTROYWND, (WPARAM)h, 0))
        return FALSE;
    /* owned windows go first */
    for (int i = 1; i < wins_top; i++)
        if (wins[i] && wins[i]->owner == w && !wins[i]->destroying)
            destroy_window(wins[i]->h);
    int was_vis = visible_chain(w);
    RECT r = w->wr;
    if (was_vis && !(w->style & WS_CHILD) && PtInRect(&r, (POINT){ mouse_x, mouse_y }))
        pointer_recheck();
    int was_active = w == active_w;
    if ((w->style & WS_CHILD) && !(w->exstyle & WS_EX_NOPARENTNOTIFY) && w->parent != desktop)
        SendMessageA(w->parent->h, WM_PARENTNOTIFY, MAKEWPARAM(WM_DESTROY, (u32)w->menu), (LPARAM)h);
    int hid = ISVIS(w);
    if (hid && (w->style & WS_CHILD))   /* this exposes what was under it */
        ShowWindow(h, SW_HIDE);
    else if (hid)
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!(w = W(h)))
        return TRUE;
    /* the focus in a child that goes passes to its parent */
    if ((w->style & WS_CHILD) && w->parent != desktop && focus_w) {
        struct wnd *f = focus_w;
        while (f && f != w && (f->style & WS_CHILD))
            f = f->parent;
        if (f == w)
            SetFocus(w->parent->h);
        if (!(w = W(h)))
            return TRUE;
    }
    /* hiding it above may have passed the activation on already */
    if (active_w == w || (was_active && !active_w)) {
        struct wnd *n = w->owner;
        if (!n || !ISVIS(n) || (n->style & WS_DISABLED))
            n = activation_fallback(w);
        activate(n && n != w ? n : NULL, 0);
    }
    if (w->shell)
        shell_notify(HSHELL_WINDOWDESTROYED, h);
    destroy_tree(w);
    if (was_vis && !hid)            /* not hidden above: expose it now */
        expose(&r);
    return TRUE;
}

/* maximized: the size and the place WM_GETMINMAXINFO gives (the work
 * area, its border outside), through SetWindowPos with SWP_STATECHANGED;
 * shown and activated, or (CreateWindow's WS_MAXIMIZE) left as it is */
static void maximize(struct wnd *w, int show)
{
    HWND h = w->h;
    RECT pr = w->parent->cr, wa;
    w->normal = w->wr;
    rc_off(&w->normal, -pr.left, -pr.top);
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    if (w->style & WS_CHILD) wa = pr, rc_off(&wa, -pr.left, -pr.top);
    int b = border_w(w);
    MINMAXINFO mm;
    minmax_default(&mm);
    mm.ptMaxPosition.x = wa.left - b; mm.ptMaxPosition.y = wa.top - b;
    mm.ptMaxSize.x = wa.right - wa.left + 2 * b; mm.ptMaxSize.y = wa.bottom - wa.top + 2 * b;
    SendMessageA(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
    if (!(w = W(h)))
        return;
    w->style |= WS_MAXIMIZE;
    w->iconic = 0;
    vis_gen++;
    w->style &= ~WS_MINIMIZE;
    SetWindowPos(h, NULL, mm.ptMaxPosition.x, mm.ptMaxPosition.y, mm.ptMaxSize.x, mm.ptMaxSize.y,
                 SWP_NOZORDER | SWP_FRAMECHANGED | 0x8000 /* SWP_STATECHANGED */ |
                 (show ? SWP_SHOWWINDOW : SWP_NOACTIVATE));
}

static BOOL show_window(HWND h, int cmd);
/* The first ShowWindow of a window with a caption and no owner uses up the
 * way to show it that the program was started with (STARTUPINFO's
 * wShowWindow). It replaces only the ordinary ways: SW_SHOWNORMAL, SW_SHOW
 * and SW_SHOWDEFAULT (tools/startprob, compared with Windows 98 SE). */
static int start_show(HWND h, int cmd)
{
    struct wnd *w = W(h);
    DWORD v[2];
    if (!w || (w->style & WS_CHILD) || w->owner || !has_caption(w) || w->pid != ME() ||
        !k32_start_use(STARTF_USESHOWWINDOW, v))
        return cmd;
    if (cmd != SW_SHOWNORMAL && cmd != SW_SHOW && cmd != SW_SHOWDEFAULT)
        return cmd;
    return v[0] == SW_SHOWDEFAULT ? SW_SHOWNORMAL : (int)v[0];
}

EXPORT BOOL WINAPI ShowWindow(HWND h, int cmd)
{
    cmd = start_show(h, cmd);
    if (USER_WAITS() && cmd != SW_HIDE) {
        /* its title is drawn below, where others may not run */
        struct wnd *t = W(h);
        if (t && !(t->style & WS_VISIBLE) && has_caption(t))
            gdi_text_ahead(NULL, t->text, (int)strlen(t->text));
    }
    in_show++;
    BOOL r = show_window(h, cmd);
    in_show--;
    struct wnd *w = W(h);
    if (w && w->need_size && cmd != SW_HIDE) {
        w->need_size = 0;
        SendMessageA(h, WM_SIZE, w->iconic ? SIZE_MINIMIZED : (w->style & WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                     w->iconic ? 0 : MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
        if ((w = W(h)) != NULL)
            SendMessageA(h, WM_MOVE, 0, MAKELPARAM(w->cr.left - w->parent->cr.left, w->cr.top - w->parent->cr.top));
    }
    return r;
}

static BOOL show_window(HWND h, int cmd)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)             /* everything is on it: it stays */
        return FALSE;
    BOOL was = (w->style & WS_VISIBLE) != 0;
    vis_gen++;
    /* a CBT hook hears of (and may stop) minimizing, maximizing, restoring */
    switch (cmd) {
    case SW_MINIMIZE: case SW_SHOWMINIMIZED: case SW_SHOWMINNOACTIVE: case SW_FORCEMINIMIZE:
    case SW_MAXIMIZE: case SW_RESTORE:
        if (hooks_cbt(HCBT_MINMAX, (WPARAM)h, cmd) || !(w = W(h)))
            return was;
        break;
    case SW_SHOWNORMAL:
        if ((w->iconic || (w->style & WS_MAXIMIZE)) && (hooks_cbt(HCBT_MINMAX, (WPARAM)h, cmd) || !(w = W(h))))
            return was;
        break;
    }
    switch (cmd) {
    case SW_HIDE:
        if (!was)
            return FALSE;
        SendMessageA(h, WM_SHOWWINDOW, FALSE, 0);
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                     ((w->style & WS_CHILD) ? SWP_NOACTIVATE : 0));
        return was;
    case SW_MINIMIZE: case SW_SHOWMINIMIZED: case SW_SHOWMINNOACTIVE: case SW_FORCEMINIMIZE:
        if (!w->iconic) {
            RECT r = w->wr;
            w->iconic = 1;
            vis_gen++;
            w->style |= WS_MINIMIZE | WS_VISIBLE;
            expose_under(w, &r, 0);
            if (w == active_w) {
                struct wnd *n = NULL;
                for (struct wnd *s = desktop->child; s; s = s->next)
                    if (s != w && ISVIS(s) && !s->iconic) { n = s; break; }
                activate(n, 0);
            }
            SendMessageA(h, WM_SIZE, SIZE_MINIMIZED, 0);
        }
        return was;
    case SW_MAXIMIZE:
        if (!(w->style & WS_MAXIMIZE))
            maximize(w, 1);
        return was;
    case SW_RESTORE: case SW_SHOWNORMAL:
        if (w->iconic) {
            w->iconic = 0;
            vis_gen++;
            w->style &= ~WS_MINIMIZE;
            repaint_whole(w);
            activate(w, 0);
            SendMessageA(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
            /* an active window that was minimized had no focus (WM_ACTIVATE
             * leaves it out): restored, it takes it, as on Windows 98 SE
             * (FSPROBE: WM_SETFOCUS after WM_SIZE, keys go to it) */
            if ((w = W(h)) == NULL)
                return was;
            if (w == active_w && !(w->style & WS_CHILD)) {
                struct wnd *f = focus_w;
                while (f && f != w)
                    f = (f->style & WS_CHILD) ? f->parent : NULL;
                if (!f)
                    SetFocus(h);
                if ((w = W(h)) == NULL)
                    return was;
            }
            if (!(w->style & WS_MAXIMIZE) || cmd == SW_SHOWNORMAL)
                break;
            return was;
        }
        if (w->style & WS_MAXIMIZE) {
            w->style &= ~WS_MAXIMIZE;
            SetWindowPos(h, NULL, w->normal.left, w->normal.top, w->normal.right - w->normal.left,
                         w->normal.bottom - w->normal.top, SWP_NOZORDER | SWP_FRAMECHANGED);
        }
        break;
    }
    if (!was || cmd == SW_SHOWNA) {    /* SW_SHOWNA goes through again for a shown window */
        SendMessageA(h, WM_SHOWWINDOW, TRUE, 0);
        if (!(w = W(h)))
            return was;
        /* a child of a hidden parent: only marked visible */
        if ((w->style & WS_CHILD) && w->parent != desktop && !visible_chain(w->parent)) {
            w->style |= WS_VISIBLE;
            w->need_size = 0;
            return was;
        }
        int noact = cmd == SW_SHOWNA || cmd == SW_SHOWNOACTIVATE || cmd == SW_SHOWMINNOACTIVE ||
                    (w->style & WS_CHILD) || (w->exstyle & WS_EX_NOACTIVATE);
        /* activated inside, before WM_WINDOWPOSCHANGED, as in Windows; the
         * frame and the background are drawn once, after the activation */
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                     (noact ? SWP_NOACTIVATE : 0));
    } else if (cmd == SW_SHOWNORMAL || cmd == SW_RESTORE) {     /* SW_SHOW: nothing to do */
        if (!(w->style & WS_CHILD))
            activate(w, 0);
    }
    return was;
}

/* The windows h owns: the visible ones are hidden, or those hidden so are
 * shown again without activation. DefWindowProc does it (WM_SHOWWINDOW),
 * a program may keep the message to itself. */
EXPORT BOOL WINAPI ShowOwnedPopups(HWND h, BOOL show)
{
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    HWND own[64];
    int n = 0;
    for (struct wnd *x = desktop->child; x && n < 64; x = x->next)
        if (x->owner == w && (show ? x->owner_hid != 0 : (x->style & WS_VISIBLE) != 0))
            own[n++] = x->h;
    while (n) {                 /* the lowest first: the order stays */
        struct wnd *x = W(own[--n]);
        if (x) {
            x->owner_hid = !show;
            SendMessageA(own[n], WM_SHOWWINDOW, show, show ? SW_PARENTOPENING : SW_PARENTCLOSING);
        }
    }
    return TRUE;
}
EXPORT BOOL WINAPI OpenIcon(HWND h) { return ShowWindow(h, SW_RESTORE); }
EXPORT BOOL WINAPI CloseWindow(HWND h) { return ShowWindow(h, SW_MINIMIZE); }
EXPORT BOOL WINAPI IsIconic(HWND h) { struct wnd *w = W(h); return w && w->iconic; }
EXPORT BOOL WINAPI IsZoomed(HWND h) { struct wnd *w = W(h); return w && (w->style & WS_MAXIMIZE); }
EXPORT BOOL WINAPI IsWindow(HWND h) { return W(h) != NULL; }
/* WS_VISIBLE on the window and its parents: a minimized window is still
 * visible (Windows 98 SE, FSPROBE) */
EXPORT BOOL WINAPI IsWindowVisible(HWND h)
{
    for (struct wnd *w = W(h); w; w = w->parent)
        if (!ISVIS(w))
            return FALSE;
    return W(h) != NULL;
}
EXPORT BOOL WINAPI IsWindowEnabled(HWND h) { struct wnd *w = W(h); return w && !(w->style & WS_DISABLED); }
EXPORT BOOL WINAPI IsWindowUnicode(HWND h) { return FALSE; }
EXPORT BOOL WINAPI EnableWindow(HWND h, BOOL on)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)
        return FALSE;
    BOOL was_disabled = (w->style & WS_DISABLED) != 0;
    if (on == was_disabled) {
        if (!on) {
            SendMessageA(h, WM_CANCELMODE, 0, 0);
            if (!(w = W(h)))
                return was_disabled;
        }
        if (on) w->style &= ~WS_DISABLED;
        else w->style |= WS_DISABLED;
        if (!on && focus_w == w)
            SetFocus(NULL);
        SendMessageA(h, WM_ENABLE, on, 0);
        invalidate(w, NULL, 1, 0);
    }
    return was_disabled;
}
