/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ---------------------------------------------------- create and destroy */

static int cascade;
static void free_window(struct wnd *w);
static void minimize(struct wnd *w, int cmd, int show);

/* The code that paints a frame, once: a page of it that is not in memory
 * yet would stop everybody while the window is drawn. It lies in two
 * places, wherever the linker puts them. */
#define FRAME_PAGES 3                   /* title_button to nc_draw_all */
static void frame_ahead(void)
{
    static int done;
    if (done)
        return;
    code_ahead((const void *)title_button, FRAME_PAGES);
    code_ahead((const void *)sysmenu_no_close, 1);
    code_ahead((const void *)gdi_text_ahead, 1);    /* called from in here, so not waited for either */
    done = 1;                           /* not before: another thread may have come here meanwhile */
}

EXPORT_TURN HWND WINAPI CreateWindowExA(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy,
                                   HWND hparent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    USER_TURN;
    HWND made;
    wnd_init();
    if (USER_WAITS() && (style & WS_CAPTION) == WS_CAPTION) {
        frame_ahead();
        title_font_ahead();
    }
    if (USER_WAITS() && !IS_INTRESOURCE(title) && (style & WS_VISIBLE) && (style & WS_CAPTION) == WS_CAPTION)
        gdi_text_ahead(NULL, title, (int)strlen(title));    /* drawn below, where others may not run */
    if ((ex & WS_EX_MDICHILD) && !(style & WS_CHILD) && menu && !IsMenu(menu))
        return NULL;                    /* the ID is only for a child */
    if ((ex & WS_EX_MDICHILD) && mdi_create_ex(ex, cname, title, style, x, y, cx, cy, hparent, inst, param, &made))
        return made;
    return create_window(ex, cname, title, style, x, y, cx, cy, hparent, menu, inst, param);
}

HWND create_window(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy, HWND hparent,
                   HMENU menu, HINSTANCE inst, LPVOID param)
{
    wnd_init();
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
    int child = IS_CHILD_STYLE(style);
    struct wnd *parent = desktop, *owner = NULL;
    if (hparent && hparent != HWND_DESKTOP) {
        struct wnd *p = W(hparent);
        if (!p) {
            SetLastError(ERROR_INVALID_WINDOW_HANDLE);
            return NULL;
        }
        if (child)
            parent = p;
        else {
            while (ISCHILD(p))
                p = p->parent;
            owner = p == desktop ? NULL : p;
        }
    } else if (child) {
        SetLastError(ERROR_TLW_WITH_WSCHILD);
        return NULL;
    }
    if (menu && !child && !IsMenu(menu)) {
        SetLastError(ERROR_INVALID_MENU_HANDLE);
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
    ex = fix_exstyle(style, ex);        /* an overlapped window gets its edge below */
    if (child)
        ex &= ~WS_EX_TOPMOST;
    else if (owner && (owner->exstyle & WS_EX_TOPMOST))
        ex |= WS_EX_TOPMOST;            /* a topmost window's owned windows are topmost too */
    w->style = style & ~WS_VISIBLE;     /* the hook sees the caller's */
    w->exstyle = ex;
    w->parent = parent;
    w->owner = owner;
    if (owner)
        owner->owns = 1;
    w->proc = c->wc.lpfnWndProc;
    w->inst = inst;
    /* a top-level window without a menu of its own gets its class's */
    if (!menu && !child && c->wc.lpszMenuName)
        menu = LoadMenuA(c->wc.hInstance ? c->wc.hInstance : inst, c->wc.lpszMenuName);
    w->menu = menu;
    if (title && !IS_INTRESOURCE(title))
        wnd_set_text(w, title);
    /* A CBT hook hears of it first. It has the numbers as they were given,
     * CW_USEDEFAULT too, and may change them; the window has no place yet. */
    CREATESTRUCTA cs = { param, inst, menu, hparent, cy, cx, y, x, (LONG)style, title, cname, ex };
    CBT_CREATEWNDA cbt = { &cs, HWND_TOP };
    HWND h = w->h;
    if (hooks_cbt(HCBT_CREATEWND, (WPARAM)h, (LPARAM)&cbt)) {
        if ((w = W(h)) != NULL) {
            SendMessageA(h, WM_NCDESTROY, 0, 0);
            if ((w = W(h)) != NULL)
                free_window(w);
        }
        return NULL;
    }
    if (!W(h))
        return NULL;
    x = cs.x; y = cs.y; cx = cs.cx; cy = cs.cy;
    /* an overlapped window always has a caption */
    if (!(style & (WS_CHILD | WS_POPUP)))
        style |= WS_CAPTION;
    if (!child)
        style |= WS_CLIPSIBLINGS;
    w->style = style & ~WS_VISIBLE;
    if (!(style & (WS_CHILD | WS_POPUP)))
        w->exstyle |= WS_EX_WINDOWEDGE; /* even with the static edge */
    w->iconic = (style & WS_MINIMIZE) != 0;
    int show = SW_SHOW;
    DWORD su[2];
    if (style & WS_POPUP) {
        /* no default place or size, as on Windows 98 */
        if (x == (int)CW_USEDEFAULT) x = y = 0;
        if (cx == (int)CW_USEDEFAULT) cx = cy = 0;
    } else if (!child) {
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
    x = cs.x = (short)x;                /* the numbers are 16 bits wide */
    y = cs.y = (short)y;
    cx = cs.cx = (short)cx;
    cy = cs.cy = (short)cy;
    /* a sizable or overlapped window's size keeps within its tracking limits */
    if (has_minmax(style)) {
        MINMAXINFO mm;
        minmax_default(w, &mm);
        SendMessageA(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
        if (!W(h))
            return NULL;
        minmax_clamp(&mm, &cx, &cy);
        cs.cx = cx;
        cs.cy = cy;
    }
    cx = imax(cx, 0);
    cy = imax(cy, 0);
    RECT pr = parent->cr;
    rc_set(&w->wr, pr.left + x, pr.top + y, pr.left + x + cx, pr.top + y + cy);
    nc_metrics(w, &w->cr);
    unlink_w(w);
    link_w(w, NULL, child);             /* children: creation order = tab order */
    if (!SendMessageA(w->h, WM_NCCREATE, 0, (LPARAM)&cs)) {
        DestroyWindow(w->h);
        return NULL;
    }
    w->std_frame = 0;
    calc_client(w);
    if (!W(w->h))
        return NULL;
    if (has_caption(w) && w->std_frame)
        ev(EVENT_OBJECT_REORDER, w->h, OBJID_WINDOW, 0);
    if (!W(w->h))
        return NULL;
    if (SendMessageA(w->h, WM_CREATE, 0, (LPARAM)&cs) == -1) {
        DestroyWindow(w->h);
        return NULL;
    }
    if (!W(w->h))
        return NULL;
    w->created = 1;
    if (ev_hooks) {
        ev(EVENT_OBJECT_CREATE, h, OBJID_WINDOW, 0);
        if (!W(h))
            return NULL;
    }
    /* children and popups hear their size and place now, an overlapped
     * window when it is first shown (as in Windows) */
    if (style & (WS_CHILD | WS_POPUP)) {
        SendMessageA(w->h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
        if (!W(h))
            return NULL;
        SendMessageA(w->h, WM_MOVE, 0, MAKELPARAM(w->cr.left - pr.left, w->cr.top - pr.top));
    } else
        w->need_size = 1;
    if (!W(h))
        return NULL;
    /* WS_MINIMIZE, WS_MAXIMIZE: put in its place here, then shown (as Windows does) */
    if (style & WS_MINIMIZE) {
        w->normal = w->wr;
        rc_off(&w->normal, -pr.left, -pr.top);
        if (w->style & WS_MAXIMIZE) {
            w->to_max = 1;
            w->style &= ~WS_MAXIMIZE;
        }
        minimize(w, SW_SHOWMINNOACTIVE, 0);
    } else if (style & WS_MAXIMIZE) {
        w->style &= ~WS_MAXIMIZE;
        if (!hooks_cbt(HCBT_MINMAX, (WPARAM)h, SW_MAXIMIZE) && W(h))
            maximize(w, 0, 0);
    }
    if (!(w = W(h)))
        return NULL;
    if (child && !(ex & WS_EX_NOPARENTNOTIFY) && parent != desktop)
        SendMessageA(parent->h, WM_PARENTNOTIFY, MAKEWPARAM(WM_CREATE, (u32)menu), (LPARAM)h);
    if ((style & WS_VISIBLE) && W(h))
        ShowWindow(h, (style & WS_MINIMIZE) && show == SW_SHOW ? SW_SHOWMINIMIZED : show);
    return W(h) ? h : NULL;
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

/* the window is gone: nothing knows its handle any more */
static void free_window(struct wnd *w)
{
    menu_window_gone(w);
    rgn_window_gone(w->h);
    kill_timers(w->h);
    if (focus_w == w) focus_w = NULL;
    if (capture_w == w) capture_w = NULL;
    sb_forget(w);
    if (active_w == w) active_w = NULL;
    if (shell_w == w) shell_w = NULL;
    if (w->owns)                    /* those that outlive it have no owner */
        for (int i = 1; i < wins_top; i++)
            if (wins[i] && wins[i]->owner == w)
                wins[i]->owner = NULL;
    save_drop(w);
    unlink_w(w);
    upd_window_gone(w);
    if (w->own.dc)
        DeleteDC(w->own.dc);
    if (w->own.rgn)
        DeleteObject(w->own.rgn);
    if (w->cls->own.h == w->h)
        w->cls->own.h = NULL;
    w->destroying = 2;
    wins[H2I(w->h)] = NULL;
    queue_window_gone(w->h);
    wnd_set_text(w, NULL);
    mem_free(w->props);
    mem_free(w->extra);
    mem_free(w);
}

/* WM_DESTROY goes to the window and then down its children, and only when
 * all have heard it WM_NCDESTROY, to the children first */
static void destroy_tell(struct wnd *w)
{
    HWND h = w->h;
    w->destroying = 1;
    clip_window_gone(h);
    dde_window_gone(h);
    SendMessageA(h, WM_DESTROY, 0, 0);
    if (!(w = W(h)))
        return;
    for (struct wnd *c = w->child; c; ) {
        HWND ch = c->h;
        if (!c->destroying) {
            destroy_tell(c);
            if (!(w = W(h)))
                return;
            if (W(ch) != c || c->parent != w) {     /* it is not there any more: look again */
                c = w->child;
                continue;
            }
        }
        c = c->next;
    }
}

static void destroy_tree(struct wnd *w)
{
    HWND h = w->h;
    if (!w->destroying)
        destroy_tell(w);
    if (!(w = W(h)))
        return;
    while (w->child)
        destroy_tree(w->child);
    SendMessageA(h, WM_NCDESTROY, 0, 0);
    free_window(w);
}

static BOOL destroy_window(HWND h);

/* only the thread that made a window destroys it, as in Windows */
EXPORT_TURN BOOL WINAPI DestroyWindow(HWND h)
{
    USER_TURN;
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
    int was_vis = visible_chain(w);
    RECT r = w->wr;
    if (was_vis && !ISCHILD(w) && PtInRect(&r, (POINT){ mouse_x, mouse_y }))
        pointer_recheck();
    int was_active = w == active_w;
    if (ISCHILD(w) && !(w->exstyle & WS_EX_NOPARENTNOTIFY) && w->parent != desktop)
        SendMessageA(w->parent->h, WM_PARENTNOTIFY, MAKEWPARAM(WM_DESTROY, (u32)w->menu), (LPARAM)h);
    int hid = ISVIS(w);
    if (hid && ISCHILD(w))   /* this exposes what was under it */
        ShowWindow(h, SW_HIDE);
    else if (hid)
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!(w = W(h)))
        return TRUE;
    /* A top-level window's owned windows go next. Those of a child, and
     * those that are no top-level windows, stay, without an owner. */
    if (w->owns && !ISCHILD(w))
        for (int i = 1; i < wins_top; i++)
            if (wins[i] && wins[i]->owner == w && wins[i]->parent == desktop && !wins[i]->destroying)
                destroy_window(wins[i]->h);
    if (!(w = W(h)))
        return TRUE;
    /* the focus in a child that goes passes to its parent */
    if (ISCHILD(w) && w->parent != desktop && focus_w) {
        struct wnd *f = focus_w;
        while (f && f != w && ISCHILD(f))
            f = f->parent;
        if (f == w)
            SetFocus(w->parent->h);
        if (!(w = W(h)))
            return TRUE;
    }
    /* hiding it above may have passed the activation on already */
    if (active_w == w || (was_active && !active_w)) {
        activate_next(w);
    } else if (w->ended && !active_w) { /* back to the window of this thread that was active before */
        struct wnd *o = W(prev_active);
        w->ended = 0;
        if (o && o->tid == w->tid && ISVIS(o) && !(o->style & WS_DISABLED) && !o->iconic)
            activate(o, 0);
        else
            activate_next(w);
        if (!active_w)                  /* there is none: now they hear it */
            activate_app(MET(), FALSE, 0);
        if (!(w = W(h)))
            return TRUE;
    }
    if (w->shell)
        shell_notify(HSHELL_WINDOWDESTROYED, h);
    ev(EVENT_OBJECT_DESTROY, h, OBJID_WINDOW, 0);
    if (!(w = W(h)))
        return TRUE;
    destroy_tree(w);
    if (was_vis && !hid)            /* not hidden above: expose it now */
        expose(&r);
    return TRUE;
}

/* the flags of a SetWindowPos that minimizes, maximizes or restores */
#define SWP_STATE (SWP_FRAMECHANGED | SWP_NOCOPYBITS | 0x8000 /* SWP_STATECHANGED */)

/* The place it comes back to: noted when it leaves it */
static void keep_normal(struct wnd *w)
{
    if (w->iconic || (w->style & WS_MAXIMIZE))
        return;
    w->normal = w->wr;
    rc_off(&w->normal, -w->parent->cr.left, -w->parent->cr.top);
}

/* maximized: the size and the place WM_GETMINMAXINFO gives, through
 * SetWindowPos with SWP_STATECHANGED (not if it was maximized, but hidden);
 * shown and activated unless flags has SWP_NOACTIVATE, or (CreateWindow's
 * WS_MAXIMIZE) left as it is */
static void reopened(HWND h);
static void maximize(struct wnd *w, int show, UINT flags)
{
    HWND h = w->h;
    int iconic = w->iconic, was_max = (w->style & WS_MAXIMIZE) != 0;
    MINMAXINFO mm;
    keep_normal(w);
    minmax_default(w, &mm);
    SendMessageA(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
    if (!(w = W(h)))
        return;
    if (iconic && (!SendMessageA(h, WM_QUERYOPEN, 0, 0) || !(w = W(h))))
        return;
    w->style |= WS_MAXIMIZE;
    w->iconic = 0;
    w->parts = iconic != 0;
    vis_gen++;
    w->style &= ~WS_MINIMIZE;
    if (w->has_max && !ISCHILD(w) && !has_minmax(w->style))
        mm.ptMaxPosition = w->maxpos;   /* a pop-up stays where it was moved to */
    else
        w->has_max = ISCHILD(w);
    w->maxpos = mm.ptMaxPosition;
    if (show && !ISVIS(w))
        w->need_size = 0;
    SetWindowPos(h, HWND_TOP, mm.ptMaxPosition.x, mm.ptMaxPosition.y, mm.ptMaxSize.x, mm.ptMaxSize.y,
                 SWP_FRAMECHANGED | (was_max ? 0 : 0x8000) | flags | (show ? ISVIS(w) ? 0 : SWP_SHOWWINDOW : SWP_NOACTIVATE) |
                 (iconic ? SWP_NOCOPYBITS : 0));
    if (iconic && show && W(h))
        reopened(h);
}

/* where a minimized window goes: out of sight, or the place it had, or
 * the first free one at the bottom of its parent (or the work area) */
static void icon_place(struct wnd *w, POINT *p)
{
    if (PARKED(w)) {
        p->x = p->y = PARK_AT;
        return;
    }
    if (w->has_min) {
        *p = w->minpos;
        return;
    }
    RECT a = w->parent->cr;
    rc_off(&a, -a.left, -a.top);
    if (w->parent == desktop)
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0);
    else if (w->parent->mdi && (w->parent->style & WS_HSCROLL))
        a.bottom += GetSystemMetrics(SM_CYHSCROLL);     /* the bar of an MDI client comes and goes */
    for (int k = 0; k < 256; k++) {
        struct wnd *s;
        icon_slot(&a, k, p);
        for (s = w->parent->child; s; s = s->next)
            if (s != w && s->iconic && s->has_min && s->minpos.x == p->x && s->minpos.y == p->y)
                break;
        if (!s)
            return;
    }
}

/* Minimized by cmd: SW_SHOWMINIMIZED leaves it active, without the focus;
 * the others put a top-level window below all the others, and SW_MINIMIZE
 * activates the next one. Its owned windows are hidden meanwhile. show 0: CreateWindow's
 * WS_MINIMIZE, already marked so. */
static void minimize(struct wnd *w, int cmd, int show)
{
    HWND h = w->h;
    int stay = cmd == SW_SHOWMINIMIZED, was_active = 0;
    if (show) {
        w->need_size = 0;
        if (w->owns) {
            ShowOwnedPopups(h, FALSE);
            if (!(w = W(h)))
                return;
        }
        was_active = w == active_w;
        if (focus_within(w)) {
            struct wnd *p = ISCHILD(w) && w->parent != desktop ? w->parent : NULL;
            SetFocus(p ? p->h : NULL);
            if (!(w = W(h)))
                return;
        }
        keep_normal(w);
        w->to_max = (w->style & WS_MAXIMIZE) != 0;
        w->style = (w->style & ~WS_MAXIMIZE) | WS_MINIMIZE;
        w->iconic = 1;
        w->parts = 1;
        vis_gen++;
    }
    POINT at;
    icon_place(w, &at);
    HWND below = stay ? HWND_TOP : HWND_BOTTOM;
    int last = ISCHILD(w) && !w->next;  /* it is there already */
    if (ISCHILD(w) && !stay) {          /* a child hears which one is the last */
        struct wnd *s = w->next;
        while (s && s->next)
            s = s->next;
        below = s ? s->h : HWND_TOP;
    }
    SetWindowPos(h, below, at.x, at.y, GetSystemMetrics(SM_CXMINIMIZED),
                 GetSystemMetrics(SM_CYMINIMIZED), SWP_STATE | (show ? SWP_SHOWWINDOW : 0) |
                 (stay ? 0 : SWP_NOACTIVATE | (last ? SWP_NOZORDER : 0)));
    /* SW_MINIMIZE and CreateWindow activate the topmost of a child's siblings */
    if ((cmd == SW_MINIMIZE || !show) && (w = W(h)) != NULL && ISCHILD(w) && w->parent != desktop)
        for (struct wnd *s = w->parent->child; s; s = s->next)
            if (ISVIS(s)) {
                if (s != w || !show)
                    SendMessageA(s->h, WM_CHILDACTIVATE, 0, 0);
                break;
            }
    if (show)
        ev(EVENT_SYSTEM_MINIMIZESTART, h, OBJID_WINDOW, 0);
    if (capture_w && (w = W(h)) != NULL && (capture_w == w || IsChild(h, capture_w->h)))
        SendMessageA(h, WM_CANCELMODE, 0, 0);   /* a menu of it ends */
    if (cmd == SW_MINIMIZE && was_active && (w = W(h)) != NULL && w == active_w)
        activate_next(w);
}

/* it was minimized and is not any more: its owned windows come back, it
 * has the focus and hears WM_ACTIVATE once more */
static void reopened(HWND h)
{
    ev(EVENT_SYSTEM_MINIMIZEEND, h, OBJID_WINDOW, 0);
    struct wnd *w = W(h);
    if (w && w->owns)
        ShowOwnedPopups(h, TRUE);
    if (!(w = W(h)))
        return;
    int late = !ISCHILD(w) && w != active_w;
    SetFocus(h);                        /* this activates it if nothing did yet */
    if (late && (w = W(h)) != NULL && w == active_w && w == focus_w)
        focus_to(h);                    /* which already gave it the focus: once more */
    if ((w = W(h)) != NULL && w == active_w)
        SendMessageA(h, WM_ACTIVATE, WA_ACTIVE, 0);
}

/* back to the place it had before it was minimized or maximized, shown and
 * activated unless flags has SWP_NOACTIVATE, all in one SetWindowPos */
static void restore(struct wnd *w, UINT flags)
{
    HWND h = w->h;
    int iconic = w->iconic;
    if (iconic && (!SendMessageA(h, WM_QUERYOPEN, 0, 0) || !(w = W(h))))
        return;
    w->style &= ~(WS_MAXIMIZE | WS_MINIMIZE);
    w->iconic = 0;
    w->need_size = 0;
    vis_gen++;
    w->parts = iconic;
    SetWindowPos(h, HWND_TOP, w->normal.left, w->normal.top, w->normal.right - w->normal.left,
                 w->normal.bottom - w->normal.top, SWP_FRAMECHANGED | 0x8000 | (iconic ? SWP_NOCOPYBITS : 0) |
                 (ISVIS(w) ? 0 : SWP_SHOWWINDOW) | (ISCHILD(w) && (flags & SWP_NOACTIVATE) ? SWP_NOZORDER : 0) | flags);
    if (iconic && W(h))
        reopened(h);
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
    if (!w || ISCHILD(w) || w->owner || !has_caption(w) || w->pid != ME() ||
        !k32_start_use(STARTF_USESHOWWINDOW, v))
        return cmd;
    if (cmd != SW_SHOWNORMAL && cmd != SW_SHOW && cmd != SW_SHOWDEFAULT)
        return cmd;
    return v[0] == SW_SHOWDEFAULT ? SW_SHOWNORMAL : (int)v[0];
}

EXPORT_TURN BOOL WINAPI ShowWindow(HWND h, int cmd)
{
    USER_TURN;
    cmd = start_show(h, cmd);
    if (USER_WAITS() && cmd != SW_HIDE) {
        /* its title is drawn below, where others may not run */
        struct wnd *t = W(h);
        if (t && !(t->style & WS_VISIBLE) && has_caption(t))
            gdi_text_ahead(NULL, t->text, (int)strlen(t->text));
    }
    in_show++;
    struct wnd *b = W(h);
    int was = b && ISVIS(b);
    BOOL r = show_window(h, cmd);
    struct wnd *w = W(h);
    if (w && ISVIS(w) && !was)
        tell_size(h);
    in_show--;
    return r;
}

static BOOL show_window(HWND h, int cmd)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)             /* everything is on it: it stays */
        return FALSE;
    BOOL was = (w->style & WS_VISIBLE) >> 24;       /* the 16 of Windows 98 SE */
    vis_gen++;
    if (cmd < SW_HIDE || cmd >= SW_FORCEMINIMIZE)   /* Windows 98 knows no such way */
        return was;
    int minimized = cmd == SW_MINIMIZE || cmd == SW_SHOWMINIMIZED || cmd == SW_SHOWMINNOACTIVE;
    int restored = cmd == SW_RESTORE || cmd == SW_SHOWNORMAL || cmd == SW_SHOWNOACTIVATE;
    /* a CBT hook hears of (and may stop) minimizing, maximizing, restoring */
    if (minimized || cmd == SW_MAXIMIZE || (restored && (w->iconic || (w->style & WS_MAXIMIZE))))
        if (hooks_cbt(HCBT_MINMAX, (WPARAM)h, cmd) || !(w = W(h)))
            return was;
    /* a child of a hidden parent: only marked visible or hidden */
    int marked = ISCHILD(w) && w->parent != desktop && !visible_chain(w->parent);
    if (cmd == SW_HIDE) {
        if (!was)
            return FALSE;
        SendMessageA(h, WM_SHOWWINDOW, FALSE, 0);
        if (!(w = W(h)))
            return was;
        if (marked)
            w->style &= ~WS_VISIBLE;
        else
            SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                         (w == active_w ? 0 : SWP_NOZORDER | SWP_NOACTIVATE));
        if ((w = W(h)) != NULL && w == focus_w && ISCHILD(w) && w->parent != desktop)
            SetFocus(w->parent->h);
        return was;
    }
    if (minimized && !w->iconic) {
        minimize(w, cmd, 1);
        return was;
    }
    if (cmd == SW_MAXIMIZE && (!was || !(w->style & WS_MAXIMIZE))) {
        maximize(w, 1, 0);
        return was;
    }
    if (restored && (w->iconic || (w->style & WS_MAXIMIZE))) {
        UINT noact = cmd == SW_SHOWNOACTIVATE ? SWP_NOACTIVATE : 0;
        if (cmd != SW_SHOWNORMAL && w->iconic && w->to_max)
            maximize(w, 1, noact);
        else
            restore(w, noact);
        return was;
    }
    if (!was || cmd == SW_SHOWNA) {    /* SW_SHOWNA goes through again for a shown window */
        if (cmd != SW_SHOWMINNOACTIVE)  /* that one is minimized already */
            SendMessageA(h, WM_SHOWWINDOW, TRUE, 0);
        if (!(w = W(h)))
            return was;
        if (marked) {
            w->style |= WS_VISIBLE;
            w->need_size = 0;
            return was;
        }
        if (w->dialog && !ISCHILD(w) && w->tid == MET() && (cmd == SW_SHOW || cmd == SW_SHOWNORMAL || cmd == SW_SHOWDEFAULT)) {
            activate(w, 0);             /* a dialog is made active while it is still hidden */
            if (!(w = W(h)))
                return was;
        }
        UINT noact = w->dialog && w == active_w ? SWP_NOACTIVATE | SWP_NOZORDER :
                     cmd == SW_SHOWNA && !ISCHILD(w) ? SWP_NOACTIVATE :     /* on top all the same */
                     cmd == SW_SHOWNA || cmd == SW_SHOWNOACTIVATE || cmd == SW_SHOWMINNOACTIVE ||
                    ISCHILD(w) || (w->exstyle & WS_EX_NOACTIVATE) ?
                     SWP_NOACTIVATE | SWP_NOZORDER : 0;
        /* activated inside, before WM_WINDOWPOSCHANGED, as in Windows; the
         * frame and the background are drawn once, after the activation */
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | noact);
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
    for (int i = 0; i < n; i++) {
        struct wnd *x = W(own[i]);
        if (x) {
            x->owner_hid = !show;
            SendMessageA(own[i], WM_SHOWWINDOW, show, show ? SW_PARENTOPENING : SW_PARENTCLOSING);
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
    BOOL was_disabled = (w->style & WS_DISABLED) >> 24;     /* 8 */
    if (!on) {                          /* also when it is disabled already */
        SendMessageA(h, WM_CANCELMODE, 0, 0);
        if (!(w = W(h)))
            return was_disabled;
    }
    if (!on == !was_disabled) {
        if (on) w->style &= ~WS_DISABLED;
        else w->style |= WS_DISABLED;
        if (!on && focus_w == w && w->tid == MET())
            SetFocus(NULL);
        ev(EVENT_OBJECT_STATECHANGE, h, OBJID_WINDOW, 0);
        SendMessageA(h, WM_ENABLE, on, 0);
        /* a program's window looks the same (Windows 98 SE); our controls do not */
        if ((w = W(h)) != NULL && ISCHILD(w) && !IS_PRIVATE(w->cls->wc.lpfnWndProc))
            invalidate(w, NULL, 1, 0);
    }
    return was_disabled;
}
