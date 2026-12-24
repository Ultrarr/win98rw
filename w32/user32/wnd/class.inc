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

/* Whose a class is and who finds it follows Windows 98 SE
 * (docs/testing/win32.md, "Window classes of several modules"). A local
 * class is found by its name and the module that registered it. The other
 * modules of the process find its application global class of that name,
 * then the system's. No instance means the program in RegisterClass,
 * UnregisterClass and CreateWindow, and nobody in GetClassInfo. */
static HINSTANCE cls_module(HINSTANCE h) { return h ? h : GetModuleHandleA(NULL); }

/* a module of this process, or a 16-bit instance */
static int cls_inst_ok(HINSTANCE h)
{
    char b[2];
    u32 v = (u32)(UINT_PTR)h;
    return v < 0x10000 || v >= 0x80000000u || h == GetModuleHandleA(NULL) || GetModuleFileNameA(h, b, sizeof b);
}

static int cls_local(const struct cls *c)
{
    return c->pid && !c->of && !(c->wc.style & CS_GLOBALCLASS);
}

/* inst: as it is given, a null one matches no local class */
static struct cls *cls_find_inst(LPCSTR name, HINSTANCE inst)
{
    enum { OWN, COPY, SHARED, SYSTEM, KINDS };  /* the process's, its copy (cls_mine), everyone's */
    struct cls *f[KINDS] = { NULL };
    for (struct cls *c = classes; c; c = c->next) {
        if ((c->pid && c->pid != ME()) || !cls_is(c, name))
            continue;
        if (cls_local(c)) {
            if (inst && c->wc.hInstance == inst)
                return c;
            continue;
        }
        int k = c->pid && !c->of ? OWN : c->builtin ? SYSTEM : c->of ? COPY : SHARED;
        if (!f[k])                      /* a copy comes before what it is a copy of */
            f[k] = c;
    }
    for (int k = 0; k < KINDS; k++)
        if (f[k])
            return f[k];
    return NULL;
}

/* windows of class c that still exist, of process pid or of any (0):
 * UnregisterClass refuses then */
static int cls_in_use(struct cls *c, DWORD pid)
{
    for (int i = 1; i < wins_top; i++)
        if (wins[i] && wins[i]->cls == c && (!pid || wins[i]->pid == pid))
            return 1;
    return 0;
}

/* the process's own class first, then its copy of a global one, then a
 * global one (the built-in ones) */
struct cls *cls_find(LPCSTR name)
{
    struct cls *g = NULL;
    for (struct cls *c = classes; c; c = c->next)
        if (cls_is(c, name)) {
            if (c->pid == ME() && !c->of)
                return c;
            if ((c->pid == ME() || !c->pid) && (!g || (c->of && !g->of)))
                g = c;
        }
    return g;
}

/* a class with room for its names; name and menu may be numbers */
static struct cls *cls_alloc(LPCSTR name, LPCSTR menu)
{
    unsigned n = IS_INTRESOURCE(name) ? 1 : (unsigned)strlen(name) + 1;
    unsigned m = IS_INTRESOURCE(menu) ? 0 : (unsigned)strlen(menu) + 1;
    struct cls *c = mem_alloc(sizeof *c + n + m);
    if (!c)
        return NULL;
    c->name = (char *)(c + 1);
    c->menu = c->name + n;
    if (n > 1)
        memcpy(c->name, name, n);
    if (m)
        memcpy(c->menu, menu, m);
    return c;
}

static void cls_set(struct cls *c, const WNDCLASSEXA *wc)
{
    c->wc = *wc;
    c->wc.lpszClassName = c->name;
    if (!IS_INTRESOURCE(wc->lpszMenuName))
        c->wc.lpszMenuName = c->menu;
}

/* classes of one name have one atom */
static ATOM cls_atom(LPCSTR name)
{
    if (IS_INTRESOURCE(name))
        return (ATOM)(u32)name;
    for (struct cls *c = classes; c; c = c->next)
        if (!stricmp_(c->name, name))
            return c->atom;
    return next_atom++;
}

#define CLASS_NAME_MAX 255              /* of a name, and of the extra bytes: what SE takes */
#define CLASS_EXTRA_MAX 40

static ATOM cls_register(const WNDCLASSEXA *wc)
{
    /* The same name again: for a local class only the module's own local
     * one is in the way, for a global one also the process's global one. */
    for (struct cls *c = classes; c; c = c->next)
        if (c->pid == ME() && !c->builtin && !c->of && cls_is(c, wc->lpszClassName) &&
            (cls_local(c) ? c->wc.hInstance == wc->hInstance : (wc->style & CS_GLOBALCLASS) != 0)) {
            SetLastError(ERROR_CLASS_ALREADY_EXISTS);
            return 0;
        }
    struct cls *c = cls_alloc(wc->lpszClassName, wc->lpszMenuName);
    if (!c) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    cls_set(c, wc);
    if (c->wc.hIcon && !c->wc.hIconSm)  /* title bar and task button: 16x16 */
        c->wc.hIconSm = icon_small_of(c->wc.hIcon);
    c->atom = cls_atom(wc->lpszClassName);
    c->next = classes;
    classes = c;
    /* An application global class of a program or of its own DLL is the
     * process's: other processes do not see it, and it goes when the
     * process ends. A global class whose window procedure is in the shared
     * arena (COMCTL32's, MSVFW32's) is everyone's: every process can call
     * that procedure. */
    c->pid = (wc->style & CS_GLOBALCLASS) && (u32)(UINT_PTR)wc->lpfnWndProc >= 0x80000000u ? 0 : ME();
    return c->atom;
}

EXPORT ATOM WINAPI RegisterClassExA(const WNDCLASSEXA *wc)
{
    if (!wc || wc->cbSize != sizeof *wc || !wc->lpszClassName || !wc->lpfnWndProc || !cls_inst_ok(wc->hInstance) ||
        (unsigned)wc->cbClsExtra > CLASS_EXTRA_MAX || (unsigned)wc->cbWndExtra > CLASS_EXTRA_MAX ||
        (!IS_INTRESOURCE(wc->lpszClassName) && strlen(wc->lpszClassName) > CLASS_NAME_MAX)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    WNDCLASSEXA x = *wc;
    x.hInstance = cls_module(x.hInstance);
    return cls_register(&x);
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
    ATOM a = cls_register(&x);
    struct cls *c = classes;
    c->builtin = 1;
    c->pid = 0;
    return a;
}

static void cls_free(struct cls *c)
{
    for (struct cls **pp = &classes; *pp; pp = &(*pp)->next)
        if (*pp == c) {
            *pp = c->next;
            break;
        }
    for (struct cls *m = classes; m; m = m->next)
        if (m->of == c)                 /* a process's copy stays, a copy of nothing */
            m->of = m;
    if (c->own.dc)
        DeleteDC(c->own.dc);
    mem_free(c);
}

/* The class that module h finds by that name, also another module's if it
 * is an application global one, but none of the system's. A class with
 * windows stays. */
EXPORT BOOL WINAPI UnregisterClassA(LPCSTR name, HINSTANCE h)
{
    struct cls *c = cls_inst_ok(h) ? cls_find_inst(name, cls_module(h)) : NULL;
    struct cls *of = c && c->of ? c->of : c;
    if (!c || c->builtin) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    int all = !of->pid && of->wc.hInstance == h;        /* COMCTL32 takes its own away */
    if (cls_in_use(c, ME()) || (all && cls_in_use(of, 0))) {
        SetLastError(ERROR_CLASS_HAS_WINDOWS);
        return FALSE;
    }
    if (c->pid)
        cls_free(c);
    if (all)
        cls_free(of);
    /* everyone's that is not this module's: the other processes keep it */
    return TRUE;
}

/* KERNEL32: this process has unloaded the DLL at h. The classes it
 * registered go, as on SE; one that still has windows stays. */
EXPORT void WINAPI W98RW_UserModuleEnd(HINSTANCE h)
{
    for (struct cls *c = classes, *next; c; c = next) {
        next = c->next;
        if (c->pid == ME() && !c->of && c->wc.hInstance == h && !cls_in_use(c, 0))
            cls_free(c);
    }
}

/* The atom, and the class. The name is the caller's own pointer; a class
 * that is not the module's own is said to be the caller's too. */
static ATOM cls_info(HINSTANCE h, LPCSTR name, WNDCLASSEXA *wc)
{
    wnd_init();                         /* it registers the built-in ones */
    struct cls *c = cls_find_inst(name, h);
    if (!c) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return 0;
    }
    *wc = c->wc;
    wc->lpszClassName = name;
    wc->hInstance = h;
    return c->atom;
}

EXPORT BOOL WINAPI GetClassInfoExA(HINSTANCE h, LPCSTR name, WNDCLASSEXA *wc)
{
    if (!wc)
        return FALSE;                   /* Windows 98: fails, the last error as it was */
    WNDCLASSEXA x;
    ATOM a = cls_info(h, name, &x);
    if (!a)
        return FALSE;
    x.cbSize = wc->cbSize;              /* SE does not look at it */
    *wc = x;
    return a;
}

EXPORT BOOL WINAPI GetClassInfoA(HINSTANCE h, LPCSTR name, WNDCLASSA *wc)
{
    WNDCLASSEXA x;
    if (!cls_info(h, name, &x))
        return FALSE;
    wc->style = x.style; wc->lpfnWndProc = x.lpfnWndProc; wc->cbClsExtra = x.cbClsExtra; wc->cbWndExtra = x.cbWndExtra;
    wc->hInstance = x.hInstance; wc->hIcon = x.hIcon; wc->hCursor = x.hCursor; wc->hbrBackground = x.hbrBackground;
    wc->lpszMenuName = x.lpszMenuName; wc->lpszClassName = x.lpszClassName;
    return TRUE;                        /* only the Ex call answers the atom */
}

EXPORT int WINAPI GetClassNameA(HWND h, LPSTR s, int n)
{
    struct wnd *w = W(h);
    if (!w || !s || n <= 0)
        return 0;
    strncpy_(s, w->cls->name, (unsigned)n);
    return (int)strlen(s);
}

/* The classes everyone uses (BUTTON, COMCTL32's) are one record here, but
 * in Win32 a change of one reaches the calling process only: SetClassLong
 * with a window procedure of the program ("global subclassing") must not
 * make other processes call an address of that program. So before the
 * change the window's process gets its own copy, which its windows, old
 * and new, then use; it goes with the process. */
static struct cls *cls_mine(struct wnd *w)
{
    struct cls *c = w->cls;
    if (c->pid || !w->pid)              /* the desktop belongs to nobody */
        return c;
    struct cls *m = cls_alloc(c->name, c->wc.lpszMenuName);
    if (!m)
        return NULL;
    cls_set(m, &c->wc);
    m->atom = c->atom;
    m->builtin = c->builtin;
    m->pid = w->pid;
    m->of = c;
    m->next = classes;
    classes = m;
    for (int i = 1; i < wins_top; i++)
        if (wins[i] && wins[i]->cls == c && wins[i]->pid == m->pid)
            wins[i]->cls = m;
    return m;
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
    struct cls *mine = cls_mine(w);
    if (!mine) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    WNDCLASSEXA *c = &mine->wc;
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
