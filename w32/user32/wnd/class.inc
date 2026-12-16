/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ---------------------------------------------------------------- classes */

/* "#32770" and the others are the classes whose atoms are those numbers
 * (MAKEINTATOM(32770) names the dialog class, as in Windows) */
static int cls_num(const char *n)
{
    if (n[0] != '#' || !n[1])
        return -1;
    int v = 0;
    for (const char *p = n + 1; *p; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10 + (*p - '0');
    }
    return v;
}

static int cls_is(struct cls *c, LPCSTR name)
{
    if (IS_INTRESOURCE(name))
        return c->atom == (ATOM)(u32)name || cls_num(c->name) == (int)(u32)name;
    return !stricmp_(c->name, name);
}

/* the process's own class first, then a global one (the built-in ones) */
struct cls *cls_find(LPCSTR name)
{
    struct cls *g = NULL;
    for (struct cls *c = classes; c; c = c->next)
        if (cls_is(c, name)) {
            if (c->pid == ME())
                return c;
            if (!c->pid && !g)
                g = c;
        }
    return g;
}

EXPORT ATOM WINAPI RegisterClassExA(const WNDCLASSEXA *wc)
{
    if (!wc || !wc->lpszClassName || !wc->lpfnWndProc) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    struct cls *old = cls_find(wc->lpszClassName);
    if (old && old->pid == ME()) {
        SetLastError(ERROR_CLASS_ALREADY_EXISTS);
        return 0;
    }
    /* a program's class of the same name as a global one hides it */
    old = NULL;
    struct cls *c = mem_alloc(sizeof *c);
    c->wc = *wc;
    c->wc.cbSize = sizeof c->wc;
    if (!IS_INTRESOURCE(wc->lpszClassName))
        strncpy_(c->name, wc->lpszClassName, sizeof c->name);
    if (wc->lpszMenuName && !IS_INTRESOURCE(wc->lpszMenuName)) {
        strncpy_(c->menu, wc->lpszMenuName, sizeof c->menu);
        c->wc.lpszMenuName = c->menu;
    }
    c->wc.lpszClassName = c->name;
    if (c->wc.hIcon && !c->wc.hIconSm)  /* title bar and task button: 16x16 */
        c->wc.hIconSm = icon_small_of(c->wc.hIcon);
    if (!old) {
        c->atom = next_atom++;
        c->next = classes;
        classes = c;
    }
    c->builtin = 0;
    c->pid = (wc->style & CS_GLOBALCLASS) ? 0 : ME();
    return c->atom;
}

EXPORT ATOM WINAPI RegisterClassA(const WNDCLASSA *w)
{
    WNDCLASSEXA x;
    memset(&x, 0, sizeof x);
    x.cbSize = sizeof x;
    x.style = w->style; x.lpfnWndProc = w->lpfnWndProc; x.cbClsExtra = w->cbClsExtra; x.cbWndExtra = w->cbWndExtra;
    x.hInstance = w->hInstance; x.hIcon = w->hIcon; x.hCursor = w->hCursor; x.hbrBackground = w->hbrBackground;
    x.lpszMenuName = w->lpszMenuName; x.lpszClassName = w->lpszClassName;
    return RegisterClassExA(&x);
}

/* the built-in classes (BUTTON, ...) are registered through this */
ATOM register_builtin(const char *name, WNDPROC p, UINT style, int extra, HBRUSH bg)
{
    WNDCLASSEXA x;
    memset(&x, 0, sizeof x);
    x.cbSize = sizeof x;
    x.style = style; x.lpfnWndProc = p; x.cbWndExtra = extra; x.hbrBackground = bg;
    x.lpszClassName = name;
    /* the cursor comes in wnd_init once the screen is there: loading it
     * needs a DC, and GetDC(NULL) itself starts wnd_init */
    if (desktop)
        x.hCursor = LoadCursorA(NULL, strcmp_(name, "Edit") ? IDC_ARROW : IDC_IBEAM);
    ATOM a = RegisterClassExA(&x);
    struct cls *c = cls_find(name);
    c->builtin = 1;
    c->pid = 0;
    return a;
}

EXPORT BOOL WINAPI UnregisterClassA(LPCSTR name, HINSTANCE h)
{
    struct cls **pp = &classes;
    for (; *pp; pp = &(*pp)->next) {
        struct cls *c = *pp;
        if (cls_is(c, name) && (c->pid == ME() || (!c->pid && !c->builtin))) {
            if (c->builtin)
                return FALSE;
            *pp = c->next;
            mem_free(c);
            return TRUE;
        }
    }
    return FALSE;
}

EXPORT BOOL WINAPI GetClassInfoExA(HINSTANCE h, LPCSTR name, WNDCLASSEXA *wc)
{
    if (!wc)
        return FALSE;                   /* Windows 98: fails, the last error as it was */
    struct cls *c = cls_find(name);
    if (!c) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    *wc = c->wc;
    return TRUE;
}

EXPORT BOOL WINAPI GetClassInfoA(HINSTANCE h, LPCSTR name, WNDCLASSA *wc)
{
    WNDCLASSEXA x;
    if (!GetClassInfoExA(h, name, &x))
        return FALSE;
    wc->style = x.style; wc->lpfnWndProc = x.lpfnWndProc; wc->cbClsExtra = x.cbClsExtra; wc->cbWndExtra = x.cbWndExtra;
    wc->hInstance = x.hInstance; wc->hIcon = x.hIcon; wc->hCursor = x.hCursor; wc->hbrBackground = x.hbrBackground;
    wc->lpszMenuName = x.lpszMenuName; wc->lpszClassName = x.lpszClassName;
    return TRUE;
}

EXPORT int WINAPI GetClassNameA(HWND h, LPSTR s, int n)
{
    struct wnd *w = W(h);
    if (!w || !s || n <= 0)
        return 0;
    strncpy_(s, w->cls->name, (unsigned)n);
    return (int)strlen(s);
}

EXPORT DWORD WINAPI GetClassLongA(HWND h, int i)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    WNDCLASSEXA *c = &w->cls->wc;
    switch (i) {
    case GCL_STYLE: return c->style;
    case GCL_WNDPROC: return (DWORD)c->lpfnWndProc;
    case GCL_CBWNDEXTRA: return (DWORD)c->cbWndExtra;
    case GCL_CBCLSEXTRA: return (DWORD)c->cbClsExtra;
    case GCL_HMODULE: return (DWORD)c->hInstance;
    case GCL_HICON: return (DWORD)c->hIcon;
    case GCL_HICONSM: return (DWORD)c->hIconSm;
    case GCL_HCURSOR: return (DWORD)c->hCursor;
    case GCL_HBRBACKGROUND: return (DWORD)c->hbrBackground;
    case GCL_MENUNAME: return (DWORD)c->lpszMenuName;
    case GCW_ATOM: return w->cls->atom;
    }
    return 0;
}

EXPORT DWORD WINAPI SetClassLongA(HWND h, int i, LONG v)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    DWORD o = GetClassLongA(h, i);
    WNDCLASSEXA *c = &w->cls->wc;
    switch (i) {
    case GCL_STYLE: c->style = (UINT)v; break;
    case GCL_WNDPROC: c->lpfnWndProc = (WNDPROC)v; break;
    case GCL_HICON: c->hIcon = (HICON)v; break;
    case GCL_HICONSM: c->hIconSm = (HICON)v; break;
    case GCL_HCURSOR: c->hCursor = (HCURSOR)v; break;
    case GCL_HBRBACKGROUND: c->hbrBackground = (HBRUSH)v; break;
    }
    return o;
}
EXPORT WORD WINAPI GetClassWord(HWND h, int i) { return (WORD)GetClassLongA(h, i); }
EXPORT WORD WINAPI SetClassWord(HWND h, int i, WORD v) { return (WORD)SetClassLongA(h, i, v); }
