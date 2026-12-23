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
    if (w->style & WS_CHILD)
        return w->parent->h;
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
    while ((w->style & WS_CHILD) && w->parent != desktop)
        w = w->parent;
    if (how == GA_ROOTOWNER)
        while (w->owner)
            w = w->owner;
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
    int dx = p->cr.left + r.left - w->wr.left, dy = p->cr.top + r.top - w->wr.top;
    rc_off(&w->wr, dx, dy);
    rc_off(&w->cr, dx, dy);
    move_children(w, dx, dy);
    if (vis) ShowWindow(h, SW_SHOWNA);
    return old;
}

EXPORT BOOL WINAPI IsChild(HWND hp, HWND h)
{
    struct wnd *p = W(hp), *w = W(h);
    if (!p || !w)
        return FALSE;
    for (; w && (w->style & WS_CHILD); w = w->parent)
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
    if (!w)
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

static struct wnd *from_point(struct wnd *w, POINT p, int skip_disabled)
{
    for (struct wnd *c = w->child; c; c = c->next) {
        if (!ISVIS(c) || c->iconic || !PtInRect(&c->wr, p) || rgn_excludes(c, p.x, p.y))
            continue;
        if (c->style & WS_CHILD) {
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

EXPORT HWND WINAPI WindowFromPoint(POINT p) { wnd_init(); return window_at(p.x, p.y)->h; }

EXPORT HWND WINAPI ChildWindowFromPointEx(HWND h, POINT p, UINT f)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    POINT s = { p.x + w->cr.left, p.y + w->cr.top };
    if (!PtInRect(&w->wr, s))
        return NULL;
    for (struct wnd *c = w->child; c; c = c->next) {
        if (((f & CWP_SKIPINVISIBLE) && !ISVIS(c)) || ((f & CWP_SKIPDISABLED) && (c->style & WS_DISABLED)))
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
    struct wnd *w = h ? W(h) : desktop;
    if (!w || !r)
        return FALSE;
    *r = w->wr;
    return TRUE;
}

EXPORT BOOL WINAPI GetClientRect(HWND h, RECT *r)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w || !r)
        return FALSE;
    rc_set(r, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    return TRUE;
}

EXPORT BOOL WINAPI ClientToScreen(HWND h, POINT *p)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return FALSE;
    p->x += w->cr.left; p->y += w->cr.top;
    return TRUE;
}

EXPORT BOOL WINAPI ScreenToClient(HWND h, POINT *p)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return FALSE;
    p->x -= w->cr.left; p->y -= w->cr.top;
    return TRUE;
}

EXPORT int WINAPI MapWindowPoints(HWND from, HWND to, POINT *p, UINT n)
{
    struct wnd *a = from ? W(from) : desktop, *b = to ? W(to) : desktop;
    if (!a || !b)
        return 0;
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
    wp->flags = 0;
    /* never SW_HIDE: a hidden window answers SW_SHOWNORMAL too */
    wp->showCmd = w->iconic ? SW_SHOWMINIMIZED : (w->style & WS_MAXIMIZE) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp->ptMinPosition.x = wp->ptMinPosition.y = -1;
    wp->ptMaxPosition.x = wp->ptMaxPosition.y = -1;
    if (w->style & WS_MAXIMIZE)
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
    RECT r = wp->rcNormalPosition;
    /* a top-level window that would be wholly off the screen is moved back
     * onto it (WINDOWPLACEMENT in the SDK); MSPAINT asks for CW_USEDEFAULT
     * here when it has no saved place */
    if (!(w->style & WS_CHILD)) {
        int cx = (int)((u32)r.right - (u32)r.left), cy = (int)((u32)r.bottom - (u32)r.top);
        if (r.left >= scr_w || r.top >= scr_h || r.right <= 0 || r.bottom <= 0) {
            int x = r.left < 0 ? 0 : r.left > scr_w - cx ? scr_w - cx : r.left;
            int y = r.top < 0 ? 0 : r.top > scr_h - cy ? scr_h - cy : r.top;
            rc_set(&r, x < 0 ? 0 : x, y < 0 ? 0 : y, 0, 0);
            r.right = r.left + cx;
            r.bottom = r.top + cy;
        }
    }
    SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, (int)wp->showCmd);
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
EXPORT BOOL WINAPI SetWindowTextA(HWND h, LPCSTR s) { return W(h) && SendMessageA(h, WM_SETTEXT, 0, (LPARAM)s); }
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
    case GWL_HWNDPARENT: return (LONG)GetParent(h);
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
    case GWL_HWNDPARENT: w->owner = W((HWND)v); return o;
    case GWL_STYLE: {
        STYLESTRUCT ss = { (DWORD)o, (DWORD)v };
        SendMessageA(h, WM_STYLECHANGING, GWL_STYLE, (LPARAM)&ss);
        int vis = (w->style & WS_VISIBLE) != ((DWORD)v & WS_VISIBLE);
        if (!(w->style & WS_CHILD))     /* a top-level window always has it, and the message says so */
            ss.styleNew |= WS_CLIPSIBLINGS;
        w->style = ss.styleNew;
        w->exstyle = edge_ex(w->style, w->exstyle);
        /* a class's own style bits do not ask for a new client area */
        if ((ss.styleNew ^ (DWORD)o) & (WS_CAPTION | WS_THICKFRAME | WS_VSCROLL | WS_HSCROLL | WS_MINIMIZE | WS_MAXIMIZE))
            calc_client(w);
        SendMessageA(h, WM_STYLECHANGED, GWL_STYLE, (LPARAM)&ss);
        if (vis) {
            if (w->style & WS_VISIBLE) repaint_whole(w);
            else expose_under(w, &w->wr, 0);
        }
        return o;
    }
    case GWL_EXSTYLE: {
        STYLESTRUCT ss = { (DWORD)o, (DWORD)v };
        SendMessageA(h, WM_STYLECHANGING, GWL_EXSTYLE, (LPARAM)&ss);
        w->exstyle = edge_ex(w->style, ss.styleNew);
        calc_client(w);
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
    if (i >= 0 && i + 2 <= w->nextra) return *(WORD *)(w->extra + i);
    return 0;
}
EXPORT WORD WINAPI SetWindowWord(HWND h, int i, WORD v)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    WORD o = GetWindowWord(h, i);
    if (i >= 0 && i + 2 <= w->nextra) *(WORD *)(w->extra + i) = v;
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

EXPORT BOOL WINAPI FlashWindow(HWND h, BOOL inv) { return FALSE; }
