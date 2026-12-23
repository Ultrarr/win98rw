/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------- tree and lookup */

EXPORT HWND WINAPI GetDesktopWindow(void) { wnd_init(); return desktop->h; }
/* the desktop when no shell has given its own */
EXPORT HWND WINAPI GetShellWindow(void) { return shell_w ? shell_w->h : GetDesktopWindow(); }

/* The shell names its desktop window, which then stays at the bottom. One
 * at a time, not a topmost one; NULL: there is none any more. */
EXPORT BOOL WINAPI SetShellWindow(HWND h)
{
    struct wnd *w = W(h);
    if (!h) {
        shell_w = NULL;
        return TRUE;
    }
    if (!w || shell_w || w->parent != desktop || (w->exstyle & WS_EX_TOPMOST))
        return FALSE;
    shell_w = w;
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return TRUE;
}

EXPORT HWND WINAPI GetParent(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    if (ISCHILD(w))
        return w->parent ? w->parent->h : NULL;
    /* only a pop-up reports its owner; an owned overlapped window has none */
    return (w->style & WS_POPUP) && w->owner ? w->owner->h : NULL;
}

EXPORT HWND WINAPI GetAncestor(HWND h, UINT how)
{
    struct wnd *w = W(h);
    if (!w || w == desktop)
        return NULL;
    if (how == GA_PARENT)
        return w->parent->h;
    if (how == GA_ROOTOWNER) {
        for (HWND p; (p = GetParent(h)) != NULL; )
            h = p;
        return h;
    }
    while (w->parent != desktop)        /* whatever the styles are */
        w = w->parent;
    return w->h;
}

EXPORT HWND WINAPI SetParent(HWND h, HWND np)
{
    struct wnd *w = W(h), *p = np ? W(np) : desktop;
    if (!w || !p || w == desktop)
        return NULL;
    for (struct wnd *a = p; a; a = a->parent)
        if (a == w) {               /* its own parent or a child's child */
            SetLastError(ERROR_INVALID_PARAMETER);
            return NULL;
        }
    HWND old = w->parent->h;
    int vis = ISVIS(w);
    if (vis) ShowWindow(h, SW_HIDE);
    RECT r = w->wr;
    rc_off(&r, -w->parent->cr.left, -w->parent->cr.top);
    unlink_w(w);
    w->parent = p;
    link_w(w, NULL, 0);
    ev(EVENT_OBJECT_PARENTCHANGE, h, OBJID_WINDOW, 0);
    if (!W(h))
        return old;
    /* it hears of the move, and a top-level one becomes active, also hidden */
    SetWindowPos(h, NULL, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    if (!(w = W(h)))
        return old;
    if (vis) ShowWindow(h, ISCHILD(w) ? SW_SHOWNA : SW_SHOW);
    return old;
}

EXPORT BOOL WINAPI IsChild(HWND hp, HWND h)
{
    struct wnd *p = W(hp), *w = W(h);
    if (!p || !w)
        return FALSE;
    for (; w && ISCHILD(w); w = w->parent)
        if (w->parent == p)
            return TRUE;
    return FALSE;
}

EXPORT HWND WINAPI GetWindow(HWND h, UINT cmd)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    switch (cmd) {
    case GW_CHILD: return w->child ? w->child->h : NULL;
    case GW_HWNDNEXT: return w->next ? w->next->h : NULL;
    case GW_HWNDPREV:
        if (!w->parent) return NULL;
        for (struct wnd *s = w->parent->child; s; s = s->next)
            if (s->next == w) return s->h;
        return NULL;
    case GW_HWNDFIRST: return w->parent ? w->parent->child->h : NULL;
    case GW_HWNDLAST:
        if (!w->parent) return NULL;
        for (struct wnd *s = w->parent->child; s; s = s->next)
            if (!s->next) return s->h;
        return NULL;
    case GW_OWNER: return w->owner ? w->owner->h : NULL;
    case GW_ENABLEDPOPUP: return NULL;
    }
    return NULL;
}

EXPORT HWND WINAPI GetTopWindow(HWND h)
{
    struct wnd *w = h ? W(h) : desktop;
    return w && w->child ? w->child->h : NULL;
}

/* The owned window (popup, dialog) of h's that was active last, if it is
 * still there; else h. MFC finds the owner of a new dialog this way
 * (CWnd::GetSafeOwner): Worms Armageddon's dialogs are owned by the menu
 * dialog that was active, and the game reads that owner's members. */
EXPORT HWND WINAPI GetLastActivePopup(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    struct wnd *p = w->last_popup ? W(w->last_popup) : NULL;
    for (struct wnd *o = p; o; o = o->owner)
        if (o == w)
            return p->h;
    return h;
}

EXPORT BOOL WINAPI EnumChildWindows(HWND h, WNDENUMPROC fn, LPARAM lp)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w || !w->child)                /* FALSE for none, too */
        return FALSE;
    for (struct wnd *c = w->child; c; ) {
        struct wnd *n = c->next;
        HWND ch = c->h;
        if (!fn(ch, lp))
            return FALSE;
        if (W(ch) && c->child && !EnumChildWindows(ch, fn, lp))
            return FALSE;
        c = W(ch) ? n : NULL;
    }
    return TRUE;
}

/* EnumWindows (t 0) and EnumThreadWindows: the top-level windows are
 * listed first, since fn may create and destroy windows */
static BOOL enum_top(DWORD t, WNDENUMPROC fn, LPARAM lp)
{
    HWND few[64], *list = few;
    int n = 0, max = 0;
    for (struct wnd *c = desktop->child; c; c = c->next)
        max++;
    if (max > 64 && !(list = mem_alloc_raw((unsigned)max * sizeof *list)))
        return FALSE;
    for (struct wnd *c = desktop->child; c && n < max; c = c->next)
        if (!t || (c->tid ? c->tid : first_pid + 1) == t)
            list[n++] = c->h;
    BOOL ok = TRUE;
    for (int i = 0; i < n && ok; i++)
        if (W(list[i]) && !fn(list[i], lp))
            ok = FALSE;
    if (list != few)
        mem_free(list);
    return ok;
}

EXPORT BOOL WINAPI EnumWindows(WNDENUMPROC fn, LPARAM lp)
{
    wnd_init();
    return enum_top(0, fn, lp);
}
EXPORT BOOL WINAPI EnumThreadWindows(DWORD t, WNDENUMPROC fn, LPARAM lp)
{
    wnd_init();
    return enum_top(t, fn, lp);
}
EXPORT BOOL WINAPI EnumDesktopWindows(HDESK d, WNDENUMPROC fn, LPARAM lp) { return EnumWindows(fn, lp); }

EXPORT HWND WINAPI FindWindowExA(HWND hp, HWND after, LPCSTR cname, LPCSTR title)
{
    wnd_init();
    struct wnd *p = hp ? W(hp) : desktop;
    if (!p)
        return NULL;
    struct wnd *c = p->child;
    if (after) {
        struct wnd *a = W(after);
        c = a && a->parent == p ? a->next : NULL;
    }
    for (; c; c = c->next) {
        if (cname && (IS_INTRESOURCE(cname) ? c->cls->atom != (ATOM)(u32)cname : stricmp_(c->cls->name, cname)))
            continue;
        if (title && strcmp_(c->text, title))
            continue;
        return c->h;
    }
    return NULL;
}
EXPORT HWND WINAPI FindWindowA(LPCSTR cname, LPCSTR title) { return FindWindowExA(NULL, NULL, cname, title); }

static struct wnd *seen_through[16];    /* windows that answered HTTRANSPARENT for this point */
static int nthrough;

static struct wnd *from_point(struct wnd *w, POINT p, int skip_disabled)
{
    for (struct wnd *c = w->child; c; c = c->next) {
        if (!ISVIS(c) || !PtInRect(&c->wr, p) || rgn_excludes(c, p.x, p.y))
            continue;
        int t = 0;
        while (t < nthrough && seen_through[t] != c)
            t++;
        if (t < nthrough)
            continue;
        if (ISCHILD(c)) {
            if (!PtInRect(&w->cr, p))
                continue;
            if (c->style & WS_DISABLED)
                return skip_disabled ? w : c;
        }
        struct wnd *d = PtInRect(&c->cr, p) ? from_point(c, p, skip_disabled) : NULL;
        return d ? d : c;
    }
    return NULL;
}

struct wnd *window_at(int x, int y)
{
    POINT p = { x, y };
    struct wnd *w = from_point(desktop, p, 1);
    return w ? w : desktop;
}

/* The window for the mouse at a point, and what it answers to WM_NCHITTEST:
 * after HTTRANSPARENT the next one below is asked, of the same thread or the
 * same top-level window (the parent of a label, a button under it). foreign: windows of other threads
 * are asked, too. */
static struct wnd *top_of(struct wnd *w)
{
    while (w && ISCHILD(w))
        w = w->parent;
    return w;
}

struct wnd *window_hit(int x, int y, int foreign, int *hit)
{
    HWND through[16];
    int n = 0;
    struct wnd *w = window_at(x, y);
    struct wnd *top = top_of(w);
    if (foreign && top && top != desktop && (top->style & WS_DISABLED)) {
        *hit = HTERROR;                 /* neither it nor a child is asked */
        return top;
    }
    for (;;) {
        DWORD tid = w->tid;
        HWND h = w->h;
        *hit = HTCLIENT;
        if (w == desktop || !(foreign || tid == GetCurrentThreadId()))
            return w;
        *hit = (int)SendMessageA(h, WM_NCHITTEST, 0, MAKELPARAM(x, y));
        if (*hit != HTTRANSPARENT || n == 16)
            return (w = W(h)) ? w : desktop;
        through[n++] = h;
        nthrough = 0;                   /* the windows may be gone: found anew */
        for (int i = 0; i < n; i++)
            if ((seen_through[nthrough] = W(through[i])) != NULL)
                nthrough++;
        struct wnd *below = window_at(x, y);
        nthrough = 0;
        w = W(h);
        if (below == desktop || (below->tid != tid && top_of(below) != top_of(w)))
            return (w = W(h)) ? w : desktop;
        w = below;
    }
}

EXPORT HWND WINAPI WindowFromPoint(POINT p)
{
    int hit;
    wnd_init();
    return window_hit(p.x, p.y, 0, &hit)->h;
}

EXPORT HWND WINAPI ChildWindowFromPointEx(HWND h, POINT p, UINT f)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    POINT s = { p.x + w->cr.left, p.y + w->cr.top };
    if (!PtInRect(&w->wr, s))
        return NULL;
    for (struct wnd *c = w->child; c; c = c->next) {
        if (((f & CWP_SKIPINVISIBLE) && !ISVIS(c)) || ((f & CWP_SKIPDISABLED) && (c->style & WS_DISABLED)) ||
            ((f & CWP_SKIPTRANSPARENT) && (c->exstyle & WS_EX_TRANSPARENT)))
            continue;
        if (PtInRect(&c->wr, s))
            return c->h;
    }
    return h;
}
EXPORT HWND WINAPI ChildWindowFromPoint(HWND h, POINT p) { return ChildWindowFromPointEx(h, p, CWP_ALL); }

/* ------------------------------------------------------ rectangles, points */

EXPORT BOOL WINAPI GetWindowRect(HWND h, RECT *r)
{
    struct wnd *w = W(h);
    if (!w || !r)
        return FALSE;
    *r = w->wr;
    return TRUE;
}

EXPORT BOOL WINAPI GetClientRect(HWND h, RECT *r)
{
    struct wnd *w = W(h);
    if (!w || !r)
        return FALSE;
    rc_set(r, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    return TRUE;
}

EXPORT BOOL WINAPI ClientToScreen(HWND h, POINT *p)
{
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    p->x += w->cr.left; p->y += w->cr.top;
    return TRUE;
}

EXPORT BOOL WINAPI ScreenToClient(HWND h, POINT *p)
{
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    p->x -= w->cr.left; p->y -= w->cr.top;
    return TRUE;
}

EXPORT int WINAPI MapWindowPoints(HWND from, HWND to, POINT *p, UINT n)
{
    struct wnd *a = from ? W(from) : desktop, *b = to ? W(to) : desktop;
    if (!a || !b) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    int dx = a->cr.left - b->cr.left, dy = a->cr.top - b->cr.top;
    for (UINT i = 0; i < n; i++) { p[i].x += dx; p[i].y += dy; }
    return MAKELONG(dx, dy);
}

EXPORT BOOL WINAPI GetWindowPlacement(HWND h, WINDOWPLACEMENT *wp)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    wp->length = sizeof *wp;
    wp->flags = (w->style & WS_MAXIMIZE) || w->to_max ? WPF_RESTORETOMAXIMIZED : 0;
    /* never SW_HIDE: a hidden window answers SW_SHOWNORMAL too */
    wp->showCmd = w->iconic ? SW_SHOWMINIMIZED : (w->style & WS_MAXIMIZE) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp->ptMinPosition.x = wp->ptMinPosition.y = -1;
    wp->ptMaxPosition.x = wp->ptMaxPosition.y = -1;
    if (w->has_min)
        wp->ptMinPosition = w->minpos;
    if (w->has_max)
        wp->ptMaxPosition = w->maxpos;
    if ((w->style & WS_MAXIMIZE) || w->iconic)
        wp->rcNormalPosition = w->normal;
    else {
        wp->rcNormalPosition = w->wr;
        rc_off(&wp->rcNormalPosition, -w->parent->cr.left, -w->parent->cr.top);
    }
    return TRUE;
}

EXPORT BOOL WINAPI SetWindowPlacement(HWND h, const WINDOWPLACEMENT *wp)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (wp->length != sizeof *wp) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RECT r = wp->rcNormalPosition;
    /* a top-level window that would be wholly off the screen is moved back
     * onto it (WINDOWPLACEMENT in the SDK); MSPAINT asks for CW_USEDEFAULT
     * here when it has no saved place */
    if (!ISCHILD(w)) {
        int cx = (int)((u32)r.right - (u32)r.left), cy = (int)((u32)r.bottom - (u32)r.top);
        if (r.left >= scr_w || r.top >= scr_h || r.right <= 0 || r.bottom <= 0) {
            int x = r.left < 0 ? 0 : r.left > scr_w - cx ? scr_w - cx : r.left;
            int y = r.top < 0 ? 0 : r.top > scr_h - cy ? scr_h - cy : r.top;
            rc_set(&r, x < 0 ? 0 : x, y < 0 ? 0 : y, 0, 0);
            r.right = r.left + cx;
            r.bottom = r.top + cy;
        }
    }
    if (wp->flags & WPF_SETMINPOSITION) {
        w->minpos = wp->ptMinPosition;
        w->has_min = w->minpos.x != -1 || w->minpos.y != -1;
        if (w->iconic && w->has_min)
            SetWindowPos(h, NULL, w->minpos.x, w->minpos.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (w->iconic || (w->style & WS_MAXIMIZE))
        w->normal = r;                  /* for when it is restored */
    else
        SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, (int)wp->showCmd);
    if ((w = W(h)) != NULL && w->iconic && (wp->flags & WPF_RESTORETOMAXIMIZED))
        w->to_max = 1;
    return TRUE;
}

/* ----------------------------------------------------- text and longs */

EXPORT int WINAPI GetWindowTextA(HWND h, LPSTR s, int n)
{
    if (n <= 0 || IsBadWritePtr(s, 1))      /* a bad buffer: 0, no fault */
        return 0;
    s[0] = 0;
    struct wnd *w = W(h);
    if (!w)
        return 0;
    if (w->pid != ME()) {           /* another process's window: its title, as Windows does */
        strncpy_(s, w->text, (unsigned)n);
        return (int)strlen(s);
    }
    return (int)SendMessageA(h, WM_GETTEXT, (WPARAM)n, (LPARAM)s);
}
EXPORT int WINAPI GetWindowTextLengthA(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    if (w->pid != ME())
        return (int)strlen(w->text);
    return (int)SendMessageA(h, WM_GETTEXTLENGTH, 0, 0);
}
EXPORT BOOL WINAPI SetWindowTextA(HWND h, LPCSTR s)
{
    struct wnd *w = W(h);
    if (w && s && USER_WAITS() && ISVIS(w) && has_caption(w))
        gdi_text_ahead(NULL, s, (int)strlen(s));    /* drawn below, where others may not run */
    return W(h) && SendMessageA(h, WM_SETTEXT, 0, (LPARAM)s);
}
EXPORT int WINAPI InternalGetWindowText(HWND h, LPWSTR s, int n)
{
    struct wnd *w = W(h);
    if (!w || n <= 0)
        return 0;
    int i = 0;
    for (; w->text[i] && i + 1 < n; i++)
        s[i] = (u8)w->text[i];
    s[i] = 0;
    return i;
}

EXPORT LONG WINAPI GetWindowLongA(HWND h, int i)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    switch (i) {
    case GWL_WNDPROC: return (LONG)w->proc;
    case GWL_HINSTANCE: return (LONG)w->inst;
    case GWL_HWNDPARENT:                /* the parent; a top-level window's owner */
        if (w->parent != desktop)
            return w->parent ? (LONG)w->parent->h : 0;
        return w->owner ? (LONG)w->owner->h : 0;
    case GWL_STYLE: return (LONG)w->style;
    case GWL_EXSTYLE: return (LONG)w->exstyle;
    case GWL_USERDATA: return w->user;
    case GWL_ID: return (LONG)w->menu;
    }
    if (i >= 0 && i + 4 <= w->nextra)
        return *(LONG *)(w->extra + i);
    SetLastError(ERROR_INVALID_INDEX);
    return 0;
}

EXPORT LONG WINAPI SetWindowLongA(HWND h, int i, LONG v)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    if (w == desktop) {                 /* the system's, not a program's */
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    LONG o = GetWindowLongA(h, i);
    switch (i) {
    case GWL_WNDPROC:
        if (v)                  /* a null procedure leaves it as it is, as in Windows */
            w->proc = (WNDPROC)v;
        return o;
    case GWL_HINSTANCE: w->inst = (HINSTANCE)v; return o;
    case GWL_HWNDPARENT: {
        struct wnd *n = W((HWND)v);
        if (w->parent != desktop)
            return (LONG)SetParent(h, (HWND)v);
        if ((v && !n) || n == w) {
            SetLastError(ERROR_INVALID_WINDOW_HANDLE);
            return 0;
        }
        w->owner = n == desktop ? NULL : n;     /* a child window, too */
        if (w->owner)
            w->owner->owns = 1;
        return o;
    }
    case GWL_STYLE: {
        STYLESTRUCT ss = { (DWORD)o, (DWORD)v };
        SendMessageA(h, WM_STYLECHANGING, GWL_STYLE, (LPARAM)&ss);
        int vis = (w->style & WS_VISIBLE) != ((DWORD)v & WS_VISIBLE);
        if (!(w = W(h)))
            return o;
        if (!IS_CHILD_STYLE(ss.styleNew))   /* a top-level window always has it, and the message says so */
            ss.styleNew |= WS_CLIPSIBLINGS;
        if (w->iconic)                      /* the same for a minimized one */
            ss.styleNew |= WS_MINIMIZE;
        w->style = ss.styleNew;
        w->exstyle = fix_exstyle(w->style, w->exstyle);
        vis_gen++;
        SendMessageA(h, WM_STYLECHANGED, GWL_STYLE, (LPARAM)&ss);
        /* the client area follows only with SWP_FRAMECHANGED */
        if (vis && (w = W(h)) != NULL) {
            saves_above(w, &w->wr);
            if (w->style & WS_VISIBLE)
                repaint_whole(w);
            else {
                struct rl l;
                rl_set(&l, &w->wr);
                if (w->parent == desktop)
                    saves_below(w, &l);
                expose_at(w, &l);
            }
        }
        return o;
    }
    case GWL_EXSTYLE: {
        STYLESTRUCT ss = { (DWORD)o, (DWORD)v };
        SendMessageA(h, WM_STYLECHANGING, GWL_EXSTYLE, (LPARAM)&ss);
        if (!(w = W(h)))
            return o;
        w->exstyle = fix_exstyle(w->style, w == shell_w ? ss.styleNew & ~WS_EX_TOPMOST : ss.styleNew);
        SendMessageA(h, WM_STYLECHANGED, GWL_EXSTYLE, (LPARAM)&ss);
        return o;
    }
    case GWL_USERDATA: w->user = v; return o;
    case GWL_ID: w->menu = (HMENU)v; return o;
    }
    if (i >= 0 && i + 4 <= w->nextra) {
        *(LONG *)(w->extra + i) = v;
        return o;
    }
    SetLastError(ERROR_INVALID_INDEX);
    return 0;
}

EXPORT WORD WINAPI GetWindowWord(HWND h, int i)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    if (i == GWL_ID) return (WORD)(u32)w->menu;
    if (i == GWL_USERDATA) return (WORD)w->user;
    if (i >= 0 && i + 2 <= w->nextra) return *(WORD *)(w->extra + i);
    SetLastError(ERROR_INVALID_INDEX);
    return 0;
}
EXPORT WORD WINAPI SetWindowWord(HWND h, int i, WORD v)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    WORD o = GetWindowWord(h, i);
    if (i >= 0 && i + 2 <= w->nextra) *(WORD *)(w->extra + i) = v;
    else if (i == GWL_USERDATA) w->user = MAKELONG(v, HIWORD(w->user));
    return o;
}

EXPORT int WINAPI GetDlgCtrlID(HWND h) { struct wnd *w = W(h); return w ? (int)(u32)w->menu : 0; }
EXPORT HWND WINAPI GetDlgItem(HWND h, int id)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    for (struct wnd *c = w->child; c; c = c->next)
        if ((int)(u32)c->menu == id)
            return c->h;
    return NULL;
}

static ATOM prop_atom(LPCSTR name)
{
    return IS_INTRESOURCE(name) ? (ATOM)(u32)name : (ATOM)RegisterWindowMessageA(name);
}
static struct prop *prop_find(struct wnd *w, ATOM a)
{
    for (int i = 0; a && i < w->nprops; i++)
        if (w->props[i].a == a)
            return &w->props[i];
    return NULL;
}

EXPORT BOOL WINAPI SetPropA(HWND h, LPCSTR name, HANDLE v)
{
    struct wnd *w = W(h);
    ATOM a = prop_atom(name);
    if (!w || !a)
        return FALSE;
    struct prop *p = prop_find(w, a);
    if (!p) {
        if (w->nprops == w->cprops) {
            int c = w->cprops ? w->cprops * 2 : 8;
            struct prop *n = mem_alloc(c * sizeof *n);
            if (!n)
                return FALSE;
            if (w->nprops)
                memcpy(n, w->props, w->nprops * sizeof *n);
            mem_free(w->props);
            w->props = n;
            w->cprops = c;
        }
        p = &w->props[w->nprops++];
        p->a = a;
    }
    p->v = v;
    return TRUE;
}
EXPORT HANDLE WINAPI GetPropA(HWND h, LPCSTR name)
{
    struct wnd *w = W(h);
    struct prop *p = w ? prop_find(w, prop_atom(name)) : NULL;
    return p ? p->v : NULL;
}
EXPORT HANDLE WINAPI RemovePropA(HWND h, LPCSTR name)
{
    struct wnd *w = W(h);
    struct prop *p = w ? prop_find(w, prop_atom(name)) : NULL;
    if (!p)
        return NULL;
    HANDLE v = p->v;
    *p = w->props[--w->nprops];
    return v;
}

EXPORT DWORD WINAPI GetWindowThreadProcessId(HWND h, DWORD *pid)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    if (pid)
        *pid = w->pid ? w->pid : first_pid;
    return w->tid ? w->tid : first_pid + 1;    /* KERNEL32: a process's first thread */
}

/* The caption changes between active and inactive, or goes back to what it
 * is; says what it was. WM_NCACTIVATE draws it. */
EXPORT BOOL WINAPI FlashWindow(HWND h, BOOL inv)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    int active = w == active_w, was = active != w->flashed, now = inv ? !was : active;
    w->flashed = now != active;
    SendMessageA(h, WM_NCACTIVATE, now, 0);
    return was;
}
