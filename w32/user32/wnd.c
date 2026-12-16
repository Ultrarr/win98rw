/* USER32.DLL for win98rw: window classes, windows, z-order, visible
 * regions, painting and the default window procedure with Windows 98
 * style frames and captions.
 *
 * Windows live in screen coordinates (wr: whole window, cr: client area).
 * A window's visible region is its rectangle, cut to the client areas of
 * its ancestors, minus every visible sibling above it (and above each
 * ancestor); WS_CLIPCHILDREN also takes the children out. Moving, showing
 * or hiding a window "exposes" screen areas: everything under them gets
 * invalidated and repaints through WM_NCPAINT, WM_ERASEBKGND and WM_PAINT.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "ddepriv.h"

static struct dyntab wn_tab = DYNTAB_INIT(struct wnd *, MAX_WND);
#define wins ((struct wnd **)wn_tab.base)
static int wins_top = 1;        /* no slot from here on was ever used: scans stop here */
struct wnd *desktop;
struct wnd *active_w, *focus_w, *capture_w;
static struct cls *classes;
static DWORD first_pid;             /* the desktop's process: the first one */
static ATOM next_atom = 0xC100;

HDC (WINAPI *gdi_screen_dc)(HWND);
void (WINAPI *gdi_set_vis)(HDC, int, int, const RECT *, int);
static void (WINAPI *gdi_track_vis)(HDC, int, const RECT *);
/* counts the changes of where windows are and which show (places, sizes,
 * order, shown or hidden): a window DC whose visible part is older is
 * recomputed on its next use (GDI32 dc_get), so a DC taken before
 * ShowWindow or before a move draws where the window is now, as in
 * Windows. InstallShield 5 takes its wizard panel's DC before showing it. */
static volatile u32 vis_gen = 1;
void (WINAPI *gdi_reset_dc)(HDC);
HWND (WINAPI *gdi_dc_window)(HDC);
void (WINAPI *gdi_cursor)(int, int, int);
void (WINAPI *gdi_cursor_shape)(const BYTE *, const BYTE *, int, int);
void (WINAPI *gdi_screen_size)(int *, int *);
int (WINAPI *gdi_rgn_rects)(HRGN, RECT *, int);
BOOL (WINAPI *gdi_fill)(HDC, const RECT *, HBRUSH);
int scr_w = 640, scr_h = 480;

#define H2I(h) ((((u32)(h)) - 0x4000) >> 2)
#define I2H(i) ((HWND)(0x4000 + ((u32)(i) << 2)))

struct wnd *W(HWND h)
{
    u32 i = H2I(h);
    if ((u32)h < 0x4000 || ((u32)h & 3) || i >= wn_tab.cap || !wins[i] || wins[i]->destroying > 1)
        return NULL;
    return wins[i];
}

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

/* ------------------------------------------------------------ geometry */

static int has_caption(struct wnd *w) { return (w->style & WS_CAPTION) == WS_CAPTION; }
static int cap_h(struct wnd *w) { return w->exstyle & WS_EX_TOOLWINDOW ? 14 : 18; }

static int border_w(struct wnd *w)
{
    if (w->style & WS_THICKFRAME) return 4;
    if ((w->style & WS_DLGFRAME) || (w->exstyle & WS_EX_DLGMODALFRAME)) return 3;
    if (w->style & WS_BORDER) return 1;
    return 0;
}

void frame_metrics(struct wnd *w, int *border, int *caption)
{
    *border = border_w(w);
    *caption = has_caption(w) ? cap_h(w) : 0;
}

/* the standard client area of w for the window rectangle wr (any
 * coordinates): what DefWindowProc answers to WM_NCCALCSIZE */
static void std_client(struct wnd *w, const RECT *wr, RECT *c)
{
    *c = *wr;
    int b = border_w(w) + (w->exstyle & WS_EX_CLIENTEDGE ? 2 : 0) + (w->exstyle & WS_EX_STATICEDGE ? 1 : 0);
    c->left += b; c->right -= b; c->top += b; c->bottom -= b;
    if (has_caption(w))
        c->top += cap_h(w);
    c->top += menu_bar_height(w, wr->right - wr->left - 2 * border_w(w));
    if (w->style & WS_VSCROLL) c->right -= GetSystemMetrics(SM_CXVSCROLL);
    if (w->style & WS_HSCROLL) c->bottom -= GetSystemMetrics(SM_CYHSCROLL);
    if (c->right < c->left) c->right = c->left;
    if (c->bottom < c->top) c->bottom = c->top;
}

/* w->cr for w->wr, as the window's procedure has it (WM_NCCALCSIZE: a
 * program may take the frame for its own, as Winamp does). old_wr/old_cr:
 * where it was before a move or resize (NULL: it is new or only its
 * style changed). Coordinates in the message are the parent's client
 * area's, ours are the screen's. */
void calc_client(struct wnd *w, const RECT *old_wr, const RECT *old_cr, WINDOWPOS *pos)
{
    if (w == desktop) {
        w->cr = w->wr;
        return;
    }
    int dx = w->parent ? w->parent->cr.left : 0, dy = w->parent ? w->parent->cr.top : 0;
    if (!w->proc || w->proc == DefWindowProcA) {
        std_client(w, &w->wr, &w->cr);
        return;
    }
    if (old_wr && old_cr) {
        NCCALCSIZE_PARAMS p;
        WINDOWPOS wp;
        memset(&wp, 0, sizeof wp);
        if (pos)
            wp = *pos;
        p.rgrc[0] = w->wr;
        p.rgrc[1] = *old_wr;
        p.rgrc[2] = *old_cr;
        for (int i = 0; i < 3; i++)
            rc_off(&p.rgrc[i], -dx, -dy);
        p.lppos = &wp;
        SendMessageA(w->h, WM_NCCALCSIZE, TRUE, (LPARAM)&p);
        if (!W(w->h))
            return;
        w->cr = p.rgrc[0];
    } else {
        RECT r = w->wr;
        rc_off(&r, -dx, -dy);
        SendMessageA(w->h, WM_NCCALCSIZE, FALSE, (LPARAM)&r);
        if (!W(w->h))
            return;
        w->cr = r;
    }
    rc_off(&w->cr, dx, dy);
    if (w->cr.right < w->cr.left) w->cr.right = w->cr.left;
    if (w->cr.bottom < w->cr.top) w->cr.bottom = w->cr.top;
}

void nc_metrics(struct wnd *w, RECT *c)
{
    *c = w->wr;
    if (w == desktop)
        return;
    int b = border_w(w) + (w->exstyle & WS_EX_CLIENTEDGE ? 2 : 0) + (w->exstyle & WS_EX_STATICEDGE ? 1 : 0);
    c->left += b; c->right -= b; c->top += b; c->bottom -= b;
    if (has_caption(w))
        c->top += cap_h(w);
    c->top += menu_bar_height(w, w->wr.right - w->wr.left - 2 * border_w(w));
    if (w->style & WS_VSCROLL) c->right -= GetSystemMetrics(SM_CXVSCROLL);
    if (w->style & WS_HSCROLL) c->bottom -= GetSystemMetrics(SM_CYHSCROLL);
    if (c->right < c->left) c->right = c->left;
    if (c->bottom < c->top) c->bottom = c->top;
}

EXPORT BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD ex)
{
    struct wnd t;
    memset(&t, 0, sizeof t);
    t.style = style; t.exstyle = ex;
    if (!(style & (WS_POPUP | WS_CHILD)))
        t.style |= WS_CAPTION;
    rc_set(&t.wr, 0, 0, 1000, 1000);
    RECT c;
    nc_metrics(&t, &c);
    r->left -= c.left; r->top -= c.top; r->right += 1000 - c.right; r->bottom += 1000 - c.bottom;
    if (menu)
        r->top -= GetSystemMetrics(SM_CYMENU);
    return TRUE;
}
EXPORT BOOL WINAPI AdjustWindowRect(RECT *r, DWORD style, BOOL menu) { return AdjustWindowRectEx(r, style, menu, 0); }

int visible_chain(struct wnd *w)
{
    for (; w; w = w->parent)
        if (!ISVIS(w) || w->iconic)
            return 0;
    return 1;
}

void vis_region(struct wnd *w, int client, struct rl *out)
{
    rl_set(out, client ? &w->cr : &w->wr);
    if (!visible_chain(w)) {
        out->n = 0;
        return;
    }
    for (struct wnd *p = w->parent; p; p = p->parent)
        rl_and(out, &p->cr);
    /* siblings above cut a window out when it has WS_CLIPSIBLINGS (top-level
     * windows always do); other children overlap, as in Windows: a group
     * box does not hide the buttons inside it */
    for (struct wnd *x = w; x->parent; x = x->parent)
        if (x->parent == desktop || (x->style & WS_CLIPSIBLINGS))
            for (struct wnd *s = x->parent->child; s && s != x; s = s->next)
                if (ISVIS(s) && !s->iconic)
                    rl_sub(out, &s->wr);
    if (client && (w == desktop || (w->style & WS_CLIPCHILDREN)))
        for (struct wnd *c = w->child; c; c = c->next)
            if (ISVIS(c) && !c->iconic)
                rl_sub(out, &c->wr);
}

/* a DC for drawing on w; clip in screen coordinates */
HDC dc_for(struct wnd *w, int client, const RECT *clip)
{
    HDC dc;
    if (client && w->owndc) {
        dc = w->owndc;
    } else {
        dc = gdi_screen_dc(w->h);
        if (client && (w->cls->wc.style & CS_OWNDC))
            w->owndc = dc;
    }
    struct rl v;
    vis_region(w, client, &v);
    if (clip)
        rl_and(&v, clip);
    RECT *o = client ? &w->cr : &w->wr;
    gdi_set_vis(dc, o->left, o->top, v.r, v.n);
    if (gdi_track_vis)
        gdi_track_vis(dc, client, clip);
    return dc;
}

/* GDI32: is h the foreground window or inside it (RealizePalette) */
static BOOL WINAPI in_foreground(HWND h)
{
    struct wnd *w = W(h);
    if (!w || !active_w)
        return TRUE;
    while (w->style & WS_CHILD && w->parent)
        w = w->parent;
    return w == active_w || w == desktop;
}

/* GDI32 asks again for a window DC's visible part (W98RW_GdiVisHook) */
static void WINAPI vis_refresh(HDC dc, HWND h, int client, const RECT *clip)
{
    struct wnd *w = h ? W(h) : NULL;
    if (!w) {
        gdi_set_vis(dc, 0, 0, NULL, 0);
        return;
    }
    struct rl v;
    vis_region(w, client, &v);
    if (clip)
        rl_and(&v, clip);
    RECT *o = client ? &w->cr : &w->wr;
    gdi_set_vis(dc, o->left, o->top, v.r, v.n);
}

/* ------------------------------------------------------------ painting */

void invalidate(struct wnd *w, const RECT *cl, int erase, int children)
{
    RECT all;
    rc_set(&all, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    RECT r = all;
    if (cl && !rc_and(&r, cl, &all))
        return;
    rc_union(&w->upd, &w->upd, &r);
    w->upd_erase |= erase;
    wake(w->tid);                   /* it has painting to do */
    qs_mark(w->tid, QS_PAINT);
    if (!children && (w->style & WS_CLIPCHILDREN))
        return;
    RECT scr = r;
    rc_off(&scr, w->cr.left, w->cr.top);
    for (struct wnd *c = w->child; c; c = c->next) {
        RECT x;
        if (ISVIS(c) && rc_and(&x, &scr, &c->wr)) {
            RECT cx;
            if (rc_and(&cx, &x, &c->cr)) {
                rc_off(&cx, -c->cr.left, -c->cr.top);
                invalidate(c, &cx, erase, children);
            }
            if (x.left < c->cr.left || x.top < c->cr.top || x.right > c->cr.right || x.bottom > c->cr.bottom)
                c->need_nc = 1;
        }
    }
}

/* w itself, without its children, has to repaint what of r is its own */
static int expose_self(struct wnd *w, const RECT *r)
{
    if (!ISVIS(w) || w->iconic)
        return 0;
    RECT x;
    if (!rc_and(&x, r, &w->wr))
        return 0;
    if (x.left < w->cr.left || x.top < w->cr.top || x.right > w->cr.right || x.bottom > w->cr.bottom)
        w->need_nc = 1;
    RECT c;
    if (rc_and(&c, &x, &w->cr)) {
        rc_off(&c, -w->cr.left, -w->cr.top);
        RECT all;
        rc_set(&all, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
        rc_and(&c, &c, &all);
        rc_union(&w->upd, &w->upd, &c);
        w->upd_erase = 1;
    }
    return 1;
}

static void expose_w(struct wnd *w, const RECT *r)
{
    if (!expose_self(w, r))
        return;
    for (struct wnd *ch = w->child; ch; ch = ch->next)
        expose_w(ch, r);
}

void expose(const RECT *r)
{
    wake(0);                        /* whoever has windows there paints */
    if (desktop)
        expose_w(desktop, r);
}

/* w no longer covers r (it moved, shrank or was hidden): its parent and the
 * windows under it repaint there. The windows above it never showed
 * through, so they are left alone: closing a window does not repaint the
 * taskbar. all: w also changed its place in the Z order, so any of its
 * siblings may have been under it. */
static void expose_under(struct wnd *w, const RECT *r, int all)
{
    struct wnd *p = w->parent;
    if (!p) {
        expose(r);
        return;
    }
    wake(0);
    for (struct wnd *a = p; a; a = a->parent)       /* a hidden parent shows nothing */
        if (!ISVIS(a) || a->iconic)
            return;
    expose_self(p, r);
    for (struct wnd *s = all ? p->child : w->next; s; s = s->next)
        if (s != w)
            expose_w(s, r);
}

/* a window of this process (or the desktop) that needs painting */
static struct wnd *pending_in(struct wnd *w, DWORD me)
{
    if (!ISVIS(w) || w->iconic)
        return NULL;
    if ((w->need_nc || !rc_empty(&w->upd)) && (w->tid == me || !w->tid))
        return w;
    for (struct wnd *c = w->child; c; c = c->next) {
        struct wnd *p = pending_in(c, me);
        if (p)
            return p;
    }
    return NULL;
}

struct wnd *paint_pending(struct wnd *from)
{
    /* A DOS VM has the whole screen: what would be painted is not seen,
     * and all of it is painted again when the screen comes back
     * (W98RW_UserScreenRestored). Windows 98 does not paint then either. */
    if (dos_screen)
        return NULL;
    return pending_in(from ? from : desktop, MET());
}

EXPORT BOOL WINAPI InvalidateRect(HWND h, const RECT *r, BOOL erase)
{
    if (!h) {
        RECT s;
        rc_set(&s, 0, 0, scr_w, scr_h);
        expose(&s);
        return TRUE;
    }
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    invalidate(w, r, erase, 0);
    return TRUE;
}

EXPORT BOOL WINAPI InvalidateRgn(HWND h, HRGN rgn, BOOL erase)
{
    if (!rgn)
        return InvalidateRect(h, NULL, erase);
    RECT box;
    GetRgnBox(rgn, &box);
    return InvalidateRect(h, &box, erase);
}

EXPORT BOOL WINAPI ValidateRect(HWND h, const RECT *r)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (!r || (r->left <= w->upd.left && r->top <= w->upd.top && r->right >= w->upd.right && r->bottom >= w->upd.bottom)) {
        rc_set(&w->upd, 0, 0, 0, 0);
        w->upd_erase = 0;
    }
    return TRUE;
}
EXPORT BOOL WINAPI ValidateRgn(HWND h, HRGN r) { return ValidateRect(h, NULL); }

EXPORT BOOL WINAPI GetUpdateRect(HWND h, RECT *r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (r)
        *r = w->upd;
    return !rc_empty(&w->upd);
}

EXPORT int WINAPI GetUpdateRgn(HWND h, HRGN r, BOOL erase)
{
    struct wnd *w = W(h);
    if (!w)
        return ERROR;
    SetRectRgn(r, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return rc_empty(&w->upd) ? NULLREGION : SIMPLEREGION;
}

/* keeps drawing on dc out of the window's update region (in the client
 * coordinates GetDC gives) */
EXPORT int WINAPI ExcludeUpdateRgn(HDC dc, HWND h)
{
    struct wnd *w = W(h);
    RECT r;
    if (!w || !dc)
        return ERROR;
    if (!rc_empty(&w->upd))
        return ExcludeClipRect(dc, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return GetClipBox(dc, &r);
}

EXPORT HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (!w || !ps)
        return NULL;
    if (w->need_nc)
        nc_paint(w);
    RECT u = w->upd, scr = u;
    rc_off(&scr, w->cr.left, w->cr.top);
    int erase = w->upd_erase, erased = w->upd_erased;
    rc_set(&w->upd, 0, 0, 0, 0);
    w->upd_erase = w->upd_erased = 0;
    /* without WS_CLIPCHILDREN the parent paints over its children: they
     * paint again afterwards, even if they already did (UpdateWindow) */
    if (!(w->style & WS_CLIPCHILDREN) && w != desktop && !rc_empty(&u))
        for (struct wnd *c = w->child; c; c = c->next) {
            RECT x, cx;
            if (ISVIS(c) && rc_and(&x, &scr, &c->wr)) {
                if (rc_and(&cx, &x, &c->cr)) {
                    rc_off(&cx, -c->cr.left, -c->cr.top);
                    invalidate(c, &cx, 1, 1);
                }
                if (x.left < c->cr.left || x.top < c->cr.top || x.right > c->cr.right || x.bottom > c->cr.bottom)
                    c->need_nc = 1;
            }
        }
    caret_hide_for_paint(w);
    HDC dc = dc_for(w, 1, &scr);
    if (w->owndc == dc)
        gdi_reset_dc(dc) , dc_for(w, 1, &scr);
    gdi_cursor(mouse_x, mouse_y, 0);
    memset(ps, 0, sizeof *ps);
    ps->hdc = dc;
    ps->rcPaint = u;
    ps->fErase = !erase && !erased;
    if (erase)
        ps->fErase = !SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
    w->painting++;
    return dc;
}

EXPORT BOOL WINAPI EndPaint(HWND h, const PAINTSTRUCT *ps)
{
    struct wnd *w = W(h);
    if (w && w->painting)
        w->painting--;
    if (ps && ps->hdc && (!w || ps->hdc != w->owndc))
        DeleteDC(ps->hdc);
    if (w)
        caret_show_after_paint(w);
    return TRUE;
}

EXPORT HDC WINAPI GetDCEx(HWND h, HRGN clip, DWORD flags)
{
    wnd_init();
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return NULL;
    HDC dc;
    if (!h) {
        /* GetDC(NULL): the whole screen, over every window */
        dc = gdi_screen_dc(desktop->h);
        gdi_set_vis(dc, 0, 0, &desktop->wr, 1);
    } else
        dc = dc_for(w, !(flags & DCX_WINDOW), NULL);
    if (w->owndc != dc)
        gdi_reset_dc(dc);
    if (clip && (flags & (DCX_INTERSECTRGN | DCX_EXCLUDERGN)))
        ExtSelectClipRgn(dc, clip, flags & DCX_EXCLUDERGN ? RGN_DIFF : RGN_AND);
    gdi_cursor(mouse_x, mouse_y, 0);
    return dc;
}
EXPORT HDC WINAPI GetDC(HWND h) { return GetDCEx(h, NULL, 0); }
EXPORT HDC WINAPI GetWindowDC(HWND h) { return GetDCEx(h, NULL, DCX_WINDOW); }

EXPORT int WINAPI ReleaseDC(HWND h, HDC dc)
{
    struct wnd *w = W(gdi_dc_window(dc));
    if (w && w->owndc == dc)
        return 1;
    return DeleteDC(dc);
}

EXPORT BOOL WINAPI UpdateWindow(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (w->need_nc)
        nc_paint(w);
    if (!rc_empty(&w->upd) && visible_chain(w))
        SendMessageA(h, WM_PAINT, 0, 0);
    return TRUE;
}

static void update_tree(struct wnd *w)
{
    UpdateWindow(w->h);
    for (struct wnd *c = w->child; c; c = c->next)
        update_tree(c);
}

EXPORT BOOL WINAPI RedrawWindow(HWND h, const RECT *r, HRGN rgn, UINT f)
{
    struct wnd *w = h ? W(h) : desktop;
    if (!w)
        return FALSE;
    RECT box, *pr = (RECT *)r;
    if (rgn) { GetRgnBox(rgn, &box); pr = &box; }
    if (f & RDW_INVALIDATE)
        invalidate(w, pr, (f & RDW_ERASE) != 0, (f & RDW_ALLCHILDREN) != 0);
    if (f & RDW_FRAME)
        w->need_nc = 1;
    if (f & RDW_VALIDATE)
        ValidateRect(w->h, pr);
    if (f & RDW_UPDATENOW) {
        if (f & RDW_ALLCHILDREN) update_tree(w);
        else UpdateWindow(w->h);
    } else if (f & RDW_ERASENOW) {
        if (w->need_nc)
            nc_paint(w);
    }
    return TRUE;
}

/* One window at a time may be locked. We do not hold back its drawing
 * while it is locked; unlocking repaints it with all its children, as on
 * Windows 98: Half-Life locks its menu while it changes the page, then
 * invalidates only the menu window, which clips its children, and counts
 * on the unlock to repaint the new page's buttons. */
static HWND locked_wnd;

EXPORT BOOL WINAPI LockWindowUpdate(HWND h)
{
    if (locked_wnd && !IsWindow(locked_wnd))
        locked_wnd = NULL;
    if (h) {
        if (locked_wnd || !W(h))
            return FALSE;
        locked_wnd = h;
        return TRUE;
    }
    HWND was = locked_wnd;
    locked_wnd = NULL;
    if (was)
        RedrawWindow(was, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    return TRUE;
}

EXPORT BOOL WINAPI ScrollWindowEx(HWND h, int dx, int dy, const RECT *scroll, const RECT *clip, HRGN upd, RECT *ur, UINT f)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    RECT r;
    rc_set(&r, 0, 0, w->cr.right - w->cr.left, w->cr.bottom - w->cr.top);
    if (scroll) rc_and(&r, &r, scroll);
    if (clip) rc_and(&r, &r, clip);
    /* move what is on the screen, then repaint the uncovered strips (the
     * visible region keeps covered parts out of the copy) */
    HDC dc = GetDC(h);
    BitBlt(dc, r.left + dx, r.top + dy, r.right - r.left, r.bottom - r.top, dc, r.left, r.top, SRCCOPY);
    ReleaseDC(h, dc);
    RECT a;
    if (dx > 0) { a = r; a.right = a.left + dx; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dx < 0) { a = r; a.left = a.right + dx; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dy > 0) { a = r; a.bottom = a.top + dy; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    if (dy < 0) { a = r; a.top = a.bottom + dy; invalidate(w, &a, (f & SW_ERASE) != 0, 0); }
    /* parts that were covered by other windows have no pixels to move */
    struct rl v;
    vis_region(w, 1, &v);
    RECT box;
    rl_box(&v, &box);
    if (v.n != 1)
        invalidate(w, &r, (f & SW_ERASE) != 0, 0);
    if (f & SW_SCROLLCHILDREN)
        for (struct wnd *c = w->child; c; c = c->next) {
            rc_off(&c->wr, dx, dy);
            rc_off(&c->cr, dx, dy);
        }
    if (ur)
        *ur = w->upd;
    if (upd)
        SetRectRgn(upd, w->upd.left, w->upd.top, w->upd.right, w->upd.bottom);
    return TRUE;
}

EXPORT BOOL WINAPI ScrollWindow(HWND h, int dx, int dy, const RECT *r, const RECT *c)
{
    return ScrollWindowEx(h, dx, dy, r, c, NULL, NULL, SW_INVALIDATE | SW_ERASE | (r ? 0 : SW_SCROLLCHILDREN));
}

EXPORT BOOL WINAPI ScrollDC(HDC dc, int dx, int dy, const RECT *r, const RECT *c, HRGN upd, RECT *ur)
{
    if (r)
        BitBlt(dc, r->left + dx, r->top + dy, r->right - r->left, r->bottom - r->top, dc, r->left, r->top, SRCCOPY);
    if (ur) SetRectEmpty(ur);
    if (upd) SetRectRgn(upd, 0, 0, 0, 0);
    return TRUE;
}

/* ------------------------------------------------------- non-client area */

static void caption_buttons(struct wnd *w, RECT *close, RECT *max, RECT *min)
{
    int b = border_w(w), ch = cap_h(w);
    int bw = ch - 2, bh = ch - 4;
    int right = w->wr.right - w->wr.left - b - 2, top = b + 2;
    rc_set(close, right - bw, top, right, top + bh);
    rc_set(max, 0, 0, 0, 0);
    rc_set(min, 0, 0, 0, 0);
    if (w->style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) {
        rc_set(max, close->left - 2 - bw, top, close->left - 2, top + bh);
        rc_set(min, max->left - bw, top, max->left, top + bh);
    }
}

/* the small icon at the left of the title bar, as in Windows 98: the
 * window's own (WM_SETICON), else its class's; a main window without one
 * gets the generic program icon. Dialogs with a modal frame and tool
 * windows have none. */
static HICON caption_icon(struct wnd *w)
{
    if (!(w->style & WS_SYSMENU) || (w->exstyle & (WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW)))
        return NULL;
    HICON h = w->icon[0] ? w->icon[0] : w->icon[1] ? w->icon[1] : w->cls->wc.hIconSm ? w->cls->wc.hIconSm : w->cls->wc.hIcon;
    if (!h && !(w->style & WS_CHILD) && (w->style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) &&
        w->cls->wc.lpfnWndProc != DefDlgProcA)
        h = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    return h;
}

static void caption_icon_rect(struct wnd *w, RECT *r)
{
    int b = border_w(w);
    rc_set(r, b + 1, b + (cap_h(w) - 1 - 16) / 2, b + 17, b + (cap_h(w) - 1 - 16) / 2 + 16);
}

static void glyph(HDC dc, const RECT *r, int kind)
{
    HPEN p = CreatePen(PS_SOLID, 1, RGB(0, 0, 0)), op = SelectObject(dc, p);
    int x = r->left + (r->right - r->left - 8) / 2, y = r->top + (r->bottom - r->top - 7) / 2;
    if (kind == 0) {                    /* close: an x two pixels thick */
        for (int i = 0; i < 2; i++) {
            MoveToEx(dc, x + i, y, NULL); LineTo(dc, x + 7 + i, y + 7);
            MoveToEx(dc, x + 6 + i, y, NULL); LineTo(dc, x - 1 + i, y + 7);
        }
    } else if (kind == 1) {             /* maximize */
        RECT b; rc_set(&b, x, y, x + 9, y + 8);
        FrameRect(dc, &b, GetStockObject(BLACK_BRUSH));
        MoveToEx(dc, x, y + 1, NULL); LineTo(dc, x + 9, y + 1);
    } else if (kind == 2) {             /* minimize */
        MoveToEx(dc, x + 1, y + 6, NULL); LineTo(dc, x + 7, y + 6);
        MoveToEx(dc, x + 1, y + 5, NULL); LineTo(dc, x + 7, y + 5);
    } else {                            /* restore */
        RECT b; rc_set(&b, x + 2, y, x + 9, y + 5);
        FrameRect(dc, &b, GetStockObject(BLACK_BRUSH));
        rc_set(&b, x, y + 3, x + 7, y + 8);
        FillRect(dc, &b, sysbrush(COLOR_BTNFACE));
        FrameRect(dc, &b, GetStockObject(BLACK_BRUSH));
    }
    SelectObject(dc, op);
    DeleteObject(p);
}

void nc_paint(struct wnd *w)
{
    w->need_nc = 0;
    if (w == desktop || !visible_chain(w))
        return;
    if (w->wr.left == w->cr.left && w->wr.top == w->cr.top && w->wr.right == w->cr.right && w->wr.bottom == w->cr.bottom)
        return;
    if (SendMessageA(w->h, WM_NCPAINT, 1, 0) == 0)
        return;
}

static struct wnd *nc_as_active, *nc_as_inactive;   /* WM_NCACTIVATE draws it so */
static void nc_draw(struct wnd *w)
{
    HDC dc = dc_for(w, 0, NULL);
    gdi_cursor(mouse_x, mouse_y, 0);
    RECT c = w->cr;
    rc_off(&c, -w->wr.left, -w->wr.top);
    ExcludeClipRect(dc, c.left, c.top, c.right, c.bottom);
    RECT r;
    rc_set(&r, 0, 0, w->wr.right - w->wr.left, w->wr.bottom - w->wr.top);
    int b = border_w(w);
    if (b >= 3) {
        draw_edge(dc, &r, EDGE_RAISED, BF_RECT | BF_ADJUST);
        for (int i = 2; i < b; i++) {
            FrameRect(dc, &r, sysbrush(COLOR_BTNFACE));
            InflateRect(&r, -1, -1);
        }
    } else if (b == 1) {
        FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
        InflateRect(&r, -1, -1);
    }
    if (has_caption(w)) {
        RECT cap = r;
        cap.bottom = cap.top + cap_h(w) - 1;
        int act = nc_as_active == w ? 1 : nc_as_inactive == w ? 0 : w == active_w || (w->style & WS_CHILD);
        FillRect(dc, &cap, sysbrush(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION));
        RECT line = cap;
        line.top = cap.bottom; line.bottom = line.top + 1;
        FillRect(dc, &line, sysbrush(COLOR_BTNFACE));
        RECT cl, mx, mn;
        caption_buttons(w, &cl, &mx, &mn);
        HFONT of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, syscolor(act ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT));
        RECT tr = cap;
        tr.left += 3;
        HICON ic = caption_icon(w);
        if (ic) {
            RECT ir;
            caption_icon_rect(w, &ir);
            DrawIconEx(dc, ir.left, ir.top, ic, 16, 16, 0, NULL, DI_NORMAL);
            tr.left = ir.right + 2;
        }
        tr.right = (w->style & WS_SYSMENU) ? (rc_empty(&mn) ? cl.left : mn.left) - 2 : cap.right;
        DrawTextA(dc, w->text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        if (w->style & WS_SYSMENU) {
            draw_button_face(dc, &cl, 0, 0);
            glyph(dc, &cl, 0);
            if (!rc_empty(&mx)) {
                draw_button_face(dc, &mx, 0, 0);
                glyph(dc, &mx, (w->style & WS_MAXIMIZE) ? 3 : 1);
                draw_button_face(dc, &mn, 0, 0);
                glyph(dc, &mn, 2);
            }
        }
        r.top = cap.bottom + 1;
    }
    int mh = menu_bar_height(w, r.right - r.left);
    if (mh) {
        RECT mb = r;
        mb.bottom = mb.top + mh - 1;
        menu_bar_draw(w, dc, &mb);
        r.top += mh;
    }
    if (w->exstyle & WS_EX_CLIENTEDGE) {
        RECT e = c;
        InflateRect(&e, 2, 2);
        if (w->style & WS_VSCROLL) e.right += GetSystemMetrics(SM_CXVSCROLL);
        if (w->style & WS_HSCROLL) e.bottom += GetSystemMetrics(SM_CYHSCROLL);
        draw_edge(dc, &e, EDGE_SUNKEN, BF_RECT);
    } else if (w->exstyle & WS_EX_STATICEDGE) {
        RECT e = c;
        InflateRect(&e, 1, 1);
        draw_edge(dc, &e, BDR_SUNKENOUTER, BF_RECT);
    }
    if (w->style & (WS_VSCROLL | WS_HSCROLL)) {
        RECT sb;
        if ((w->style & WS_VSCROLL) && (w->style & WS_HSCROLL)) {
            rc_set(&sb, c.right, c.bottom, c.right + GetSystemMetrics(SM_CXVSCROLL), c.bottom + GetSystemMetrics(SM_CYHSCROLL));
            FillRect(dc, &sb, sysbrush(COLOR_BTNFACE));
        }
    }
    DeleteDC(dc);
    if (w->style & WS_VSCROLL)
        sb_paint(w, SB_VERT);
    if (w->style & WS_HSCROLL)
        sb_paint(w, SB_HORZ);
}

int hit_test(struct wnd *w, int x, int y)
{
    POINT p = { x, y };
    if (!PtInRect(&w->wr, p))
        return HTNOWHERE;
    if (PtInRect(&w->cr, p))
        return HTCLIENT;
    int lx = x - w->wr.left, ly = y - w->wr.top, b = border_w(w);
    int W_ = w->wr.right - w->wr.left, H_ = w->wr.bottom - w->wr.top;
    if ((w->style & WS_THICKFRAME) && !(w->style & WS_MAXIMIZE)) {
        int l = lx < b, r = lx >= W_ - b, t = ly < b, bt = ly >= H_ - b;
        int cl = lx < 16, cr = lx >= W_ - 16, ct = ly < 16, cb = ly >= H_ - 16;
        if ((t && cl) || (l && ct)) return HTTOPLEFT;
        if ((t && cr) || (r && ct)) return HTTOPRIGHT;
        if ((bt && cl) || (l && cb)) return HTBOTTOMLEFT;
        if ((bt && cr) || (r && cb)) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (bt) return HTBOTTOM;
    }
    if (has_caption(w) && ly >= b && ly < b + cap_h(w)) {
        RECT cl, mx, mn;
        caption_buttons(w, &cl, &mx, &mn);
        POINT q = { lx, ly };
        if (w->style & WS_SYSMENU) {
            RECT ir;
            caption_icon_rect(w, &ir);
            if (PtInRect(&ir, q) && caption_icon(w)) return HTSYSMENU;
            if (PtInRect(&cl, q)) return HTCLOSE;
            if (PtInRect(&mx, q)) return HTMAXBUTTON;
            if (PtInRect(&mn, q)) return HTMINBUTTON;
        }
        return HTCAPTION;
    }
    {
        int mtop = b + (has_caption(w) ? cap_h(w) : 0), mh = menu_bar_height(w, W_ - 2 * b);
        if (mh && ly >= mtop && ly < mtop + mh) return HTMENU;
    }
    if (w->style & WS_VSCROLL && lx >= w->cr.right - w->wr.left) return HTVSCROLL;
    if (w->style & WS_HSCROLL && ly >= w->cr.bottom - w->wr.top) return HTHSCROLL;
    return HTBORDER;
}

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

/* ------------------------------------------------------------- activation */

/* WM_ACTIVATEAPP when the active window moves to another thread: FALSE to
 * the top-level windows of the thread that had it (lParam: the new
 * thread), TRUE to those of the new one (lParam: the old thread). Windows
 * of the calling thread get it sent; those of other threads get it posted
 * (our choice: no cross-process round trip for every activation, the
 * other thread sees it in order with its other messages). */
static DWORD app_tid;                   /* the thread that has the active window (0: none yet) */

/* The foreground lock of Windows 98 (SetForegroundWindow in the SDK): a
 * process may take the active window from another process only if it
 * is the foreground process, got the last user input, was started by
 * one of those two, the foreground's thread is hung or gone, or the
 * user has not touched the keyboard or mouse for the lock's timeout
 * (Windows 98's ForegroundLockTimeout default, 200 s). Otherwise its
 * window is shown where it is asked but stays inactive (an installer's
 * last dialog does not pause the video it has just started). The
 * user's own switches (a click, Alt+Tab, Close Program) always go. */
DWORD fg_input_pid, fg_input_ms;        /* the process that got the last key or button (msg.c) */
#define FG_LOCK_MS 200000u

static DWORD parent_of(DWORD pid)
{
    static DWORD (WINAPI *get)(DWORD);
    if (!get)
        get = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_ProcessParent");
    return get && pid ? get(pid) : 0;
}

static int may_take_foreground(struct wnd *w, int how)
{
    struct wnd *a = active_w;
    if ((how & ACT_USER) || !w || !a || w->pid == a->pid || a->destroying || !ISVIS(a))
        return 1;
    DWORD me = GetCurrentProcessId(), up = parent_of(me);
    if (me == a->pid || me == fg_input_pid || (up && (up == a->pid || up == fg_input_pid)))
        return 1;
    if (!a->tid || thread_hung(a->tid))
        return 1;
    return GetTickCount() - fg_input_ms > FG_LOCK_MS;
}
static void activate_app(DWORD tid, BOOL on, DWORD other)
{
    HWND list[64];
    int n = 0;
    if (!tid)
        return;
    for (struct wnd *s = desktop->child; s && n < 64; s = s->next)
        if (s->tid == tid)
            list[n++] = s->h;
    for (int i = 0; i < n; i++) {
        if (!W(list[i]))
            continue;                   /* gone under an earlier call */
        if (tid == MET())
            SendMessageA(list[i], WM_ACTIVATEAPP, on, (LPARAM)other);
        else
            post(list[i], WM_ACTIVATEAPP, on, (LPARAM)other);
    }
}

/* activation messages to a window of another thread go without waiting
 * for it (that thread handles them in its own loop, as in Windows 98):
 * one that sleeps or is hung does not hold up the thread that activates */
static void act_send(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return;
    if (!w->tid || w->tid == MET())
        SendMessageA(h, m, wp, lp);
    else
        SendNotifyMessageA(h, m, wp, lp);
}

void activate(struct wnd *w, int how)
{
    int mouse = how & ACT_CLICK;
    while (w && (w->style & WS_CHILD))
        w = w->parent;
    if (w == desktop)
        w = NULL;
    if (w == active_w)
        return;
    if (!may_take_foreground(w, how))
        return;
    /* a CBT hook hears of it first and may forbid it */
    if (w) {
        CBTACTIVATESTRUCT ca = { mouse != 0, active_w ? active_w->h : NULL };
        HWND h = w->h;
        if (hooks_cbt(HCBT_ACTIVATE, (WPARAM)h, (LPARAM)&ca) || !(w = W(h)))
            return;
    }
    if (w && w->pid != fg_input_pid)
        fg_input_pid = w->pid;          /* the new foreground process has the input's right now */
    struct wnd *old = active_w;
    if (old && W(old->h)) {
        act_send(old->h, WM_NCACTIVATE, FALSE, 0);
        act_send(old->h, WM_ACTIVATE, WA_INACTIVE, (LPARAM)(w ? w->h : NULL));
    }
    active_w = w;
    for (struct wnd *o = w; o; o = o->owner)
        o->last_popup = w->h;
    DWORD ntid = w ? w->tid : 0, otid = app_tid;
    if (!w) {
        if (ntid != app_tid) {
            app_tid = ntid;
            activate_app(otid, FALSE, ntid);
        }
        if (focus_w) {
            struct wnd *f = focus_w;
            focus_w = NULL;
            if (W(f->h))
                act_send(f->h, WM_KILLFOCUS, 0, 0);
        }
        return;
    }
    /* the order of Windows: the palette (now in the foreground, it can go
     * into the hardware; GDI32 realizes the palettes of background windows
     * without changing it), to the top, WM_ACTIVATEAPP, WM_NCACTIVATE,
     * WM_ACTIVATE (whose default sets the focus) */
    HWND h = w->h;
    act_send(h, WM_QUERYNEWPALETTE, 0, 0);
    if (!(w = W(h)))
        return;
    if (w != desktop->child && ISVIS(w))
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (ntid != app_tid) {
        app_tid = ntid;
        activate_app(otid, FALSE, ntid);
        activate_app(ntid, TRUE, otid);
    }
    if (!(w = W(h)))
        return;
    act_send(h, WM_NCACTIVATE, TRUE, 0);
    act_send(h, WM_ACTIVATE, mouse ? WA_CLICKACTIVE : WA_ACTIVE, (LPARAM)(old ? old->h : NULL));
    if ((w = W(h)) != NULL && w->shell)
        shell_notify(HSHELL_WINDOWACTIVATED, h);
}

EXPORT HWND WINAPI SetActiveWindow(HWND h)
{
    HWND o = active_w ? active_w->h : NULL;
    struct wnd *w = W(h);
    if (h && !w)
        return NULL;
    activate(w, 0);
    return o;
}
EXPORT HWND WINAPI GetActiveWindow(void) { return active_w ? active_w->h : NULL; }
EXPORT HWND WINAPI GetForegroundWindow(void) { return GetActiveWindow(); }
EXPORT BOOL WINAPI SetForegroundWindow(HWND h) { SetActiveWindow(h); return TRUE; }
EXPORT HWND WINAPI GetFocus(void) { return focus_w ? focus_w->h : NULL; }

EXPORT HWND WINAPI SetFocus(HWND h)
{
    struct wnd *w = W(h), *o = focus_w;
    HWND oh = o ? o->h : NULL;
    if (h && !w)
        return NULL;
    if (w == o)
        return oh;
    if (w) {
        struct wnd *top = w;
        while (top->style & WS_CHILD)
            top = top->parent;
        if (top != active_w)
            activate(top, 0);
        if (top != active_w)            /* the foreground lock kept it inactive */
            return NULL;
    }
    if (hooks_cbt(HCBT_SETFOCUS, (WPARAM)h, (LPARAM)oh) || (h && !(w = W(h))))
        return NULL;                /* a CBT hook forbade it */
    focus_w = w;
    if (o && W(oh))
        SendMessageA(oh, WM_KILLFOCUS, (WPARAM)h, 0);
    if (w && focus_w == w)
        SendMessageA(h, WM_SETFOCUS, (WPARAM)oh, 0);
    return oh;
}

EXPORT HWND WINAPI GetCapture(void) { return capture_w ? capture_w->h : NULL; }
EXPORT HWND WINAPI SetCapture(HWND h)
{
    HWND o = GetCapture();
    capture_w = W(h);
    return o;
}
EXPORT BOOL WINAPI ReleaseCapture(void)
{
    struct wnd *o = capture_w;
    capture_w = NULL;
    if (o && W(o->h))
        SendMessageA(o->h, WM_CAPTURECHANGED, 0, 0);
    return TRUE;
}

/* ---------------------------------------------------- create and destroy */

static int cascade;

EXPORT HWND WINAPI CreateWindowExA(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy,
                                   HWND hparent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    wnd_init();
    struct cls *c = cls_find(cname);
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
    if (!(style & (WS_CHILD | WS_POPUP)))
        style |= WS_CAPTION | WS_CLIPSIBLINGS;  /* overlapped windows always have a caption */
    if ((ex & WS_EX_DLGMODALFRAME) && !(style & WS_THICKFRAME))
        style |= WS_DLGFRAME;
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
    if (!(style & WS_CHILD)) {
        if (x == (int)CW_USEDEFAULT) {
            x = 16 + (cascade % 8) * 24;
            y = 16 + (cascade % 8) * 24;
            cascade++;
        }
        if (cx == (int)CW_USEDEFAULT) {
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
    CREATESTRUCTA cs = { param, inst, menu, hparent, cy, cx, y, x, (LONG)style, title, cname, ex };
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
    calc_client(w, NULL, NULL, NULL);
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
        ShowWindow(w->h, (style & WS_MINIMIZE) ? SW_SHOWMINIMIZED : SW_SHOW);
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
    unlink_w(w);
    if (w->owndc)
        DeleteDC(w->owndc);
    w->destroying = 2;
    wins[H2I(w->h)] = NULL;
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
        if (!n || !ISVIS(n))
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
EXPORT BOOL WINAPI ShowWindow(HWND h, int cmd)
{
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
    if (!w)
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

EXPORT BOOL WINAPI ShowOwnedPopups(HWND h, BOOL show) { return TRUE; }
EXPORT BOOL WINAPI OpenIcon(HWND h) { return ShowWindow(h, SW_RESTORE); }
EXPORT BOOL WINAPI CloseWindow(HWND h) { return ShowWindow(h, SW_MINIMIZE); }
EXPORT BOOL WINAPI IsIconic(HWND h) { struct wnd *w = W(h); return w && w->iconic; }
EXPORT BOOL WINAPI IsZoomed(HWND h) { struct wnd *w = W(h); return w && (w->style & WS_MAXIMIZE); }
EXPORT BOOL WINAPI IsWindow(HWND h) { return W(h) != NULL; }
EXPORT BOOL WINAPI IsWindowVisible(HWND h) { struct wnd *w = W(h); return w && visible_chain(w); }
EXPORT BOOL WINAPI IsWindowEnabled(HWND h) { struct wnd *w = W(h); return w && !(w->style & WS_DISABLED); }
EXPORT BOOL WINAPI IsWindowUnicode(HWND h) { return FALSE; }
EXPORT BOOL WINAPI EnableWindow(HWND h, BOOL on)
{
    struct wnd *w = W(h);
    if (!w)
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

/* ------------------------------------------------------- tree and lookup */

EXPORT HWND WINAPI GetDesktopWindow(void) { wnd_init(); return desktop->h; }
EXPORT HWND WINAPI GetShellWindow(void) { return GetDesktopWindow(); }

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
    wp->showCmd = w->iconic ? SW_SHOWMINIMIZED : (w->style & WS_MAXIMIZE) ? SW_SHOWMAXIMIZED : ISVIS(w) ? SW_SHOWNORMAL : SW_HIDE;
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
    const RECT *r = &wp->rcNormalPosition;
    SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, (int)wp->showCmd);
    return TRUE;
}

/* ----------------------------------------------------- text and longs */

EXPORT int WINAPI GetWindowTextA(HWND h, LPSTR s, int n)
{
    if (!s || n <= 0)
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
        w->style = ss.styleNew;
        calc_client(w, NULL, NULL, NULL);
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
        w->exstyle = ss.styleNew;
        calc_client(w, NULL, NULL, NULL);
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

/* ------------------------------------------------------ default procedure */

static LRESULT nc_lbutton(struct wnd *w, int hit, LPARAM lp)
{
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    switch (hit) {
    /* the caption moves the window, the sizing border sizes it: as
     * Windows, through WM_SYSCOMMAND (SC_MOVE + HTCAPTION, SC_SIZE + the
     * WMSZ_ edge), which a program may take for itself */
    case HTCAPTION:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_MOVE + HTCAPTION, lp);
        return 0;
    case HTLEFT: case HTRIGHT: case HTTOP: case HTBOTTOM:
    case HTTOPLEFT: case HTTOPRIGHT: case HTBOTTOMLEFT: case HTBOTTOMRIGHT:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_SIZE + (hit - HTLEFT + WMSZ_LEFT), lp);
        return 0;
    case HTCLOSE:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_CLOSE, lp);
        return 0;
    case HTSYSMENU:                     /* the title bar icon: the system menu */
        SendMessageA(w->h, WM_SYSCOMMAND, SC_KEYMENU, ' ');
        return 0;
    case HTMAXBUTTON:
        SendMessageA(w->h, WM_SYSCOMMAND, (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE, lp);
        return 0;
    case HTMINBUTTON:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_MINIMIZE, lp);
        return 0;
    case HTMENU:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_MOUSEMENU, lp);
        return 0;
    case HTVSCROLL:
        sb_track(w, SB_VERT, x, y);
        return 0;
    case HTHSCROLL:
        sb_track(w, SB_HORZ, x, y);
        return 0;
    }
    return 0;
}

EXPORT LRESULT WINAPI DefWindowProcA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    switch (m) {
    case WM_NCCREATE:
        if (lp && ((CREATESTRUCTA *)lp)->lpszName && !IS_INTRESOURCE(((CREATESTRUCTA *)lp)->lpszName))
            wnd_set_text(w, ((CREATESTRUCTA *)lp)->lpszName);
        return TRUE;
    case WM_NCCALCSIZE: {
        RECT *r = wp ? &((NCCALCSIZE_PARAMS *)lp)->rgrc[0] : (RECT *)lp;
        if (r) {
            RECT c;
            std_client(w, r, &c);
            *r = c;
        }
        return 0;
    }
    case WM_NCPAINT:
        nc_draw(w);
        return 0;
    case WM_NCACTIVATE:
        /* the caption is drawn as wParam says, here (no WM_NCPAINT, as in Windows);
         * not when the whole frame is about to be drawn anyway (a window being
         * shown by its own thread: SetWindowPos draws it before it returns) */
        if (visible_chain(w) && !EqualRect(&w->wr, &w->cr) && !(w->need_nc && w->tid == GetCurrentThreadId())) {
            if (wp) nc_as_active = w; else nc_as_inactive = w;
            nc_draw(w);
            nc_as_active = nc_as_inactive = NULL;
        }
        return TRUE;
    case WM_NCHITTEST:
        return hit_test(w, (short)LOWORD(lp), (short)HIWORD(lp));
    case WM_NCLBUTTONDOWN:
        return nc_lbutton(w, (int)wp, lp);
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTVSCROLL || wp == HTHSCROLL)
            return nc_lbutton(w, (int)wp, lp);
        if (wp == HTSYSMENU)
            SendMessageA(h, WM_SYSCOMMAND, SC_CLOSE, lp);
        if (wp == HTCAPTION && (w->style & WS_MAXIMIZEBOX))
            SendMessageA(h, WM_SYSCOMMAND, (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE, lp);
        return 0;
    case WM_ERASEBKGND: {
        HBRUSH b = w->cls->wc.hbrBackground;
        if (!b)
            return 0;
        if ((u32)b <= COLOR_MENUBAR + 1)
            b = sysbrush((int)(u32)b - 1);
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, b);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETTEXT:
        wnd_set_text(w, (const char *)lp);
        if (has_caption(w)) {
            w->need_nc = 1;
            nc_paint(w);
        }
        if (w->shell)
            shell_notify(HSHELL_REDRAW, h);
        return TRUE;
    case WM_GETTEXT: {
        if (!wp || !lp)
            return 0;
        strncpy_((char *)lp, w->text, (unsigned)wp);
        return (LRESULT)strlen((char *)lp);
    }
    case WM_GETTEXTLENGTH:
        return (LRESULT)strlen(w->text);
    case WM_SETICON: {
        HICON old = w->icon[wp == ICON_BIG];
        w->icon[wp == ICON_BIG] = (HICON)lp;
        if (has_caption(w)) {
            w->need_nc = 1;
            nc_paint(w);
        }
        if (w->shell)
            shell_notify(HSHELL_REDRAW, h);
        return (LRESULT)old;
    }
    case WM_GETICON:                    /* ICON_SMALL2 falls back on the big one and the class's */
        if (wp == ICON_BIG || wp == ICON_SMALL)
            return (LRESULT)w->icon[wp == ICON_BIG];
        return (LRESULT)(w->icon[0] ? w->icon[0] : w->icon[1] ? w->icon[1] : w->cls->wc.hIconSm);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_SYSCOMMAND:
        switch (wp & 0xFFF0) {
        case SC_CLOSE: SendMessageA(h, WM_CLOSE, 0, 0); break;
        case SC_MINIMIZE: ShowWindow(h, SW_MINIMIZE); break;
        case SC_MAXIMIZE: ShowWindow(h, SW_MAXIMIZE); break;
        case SC_RESTORE: ShowWindow(h, SW_RESTORE); break;
        case SC_KEYMENU: case SC_MOUSEMENU: menu_sys_command(w, wp, lp); break;
        case SC_MOVE: case SC_SIZE: size_move(w, wp, lp); break;
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_F4 && (lp & (1 << 29)))
            SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_CLOSE, 0);
        else if (wp == VK_F10 && (GetKeyState(VK_SHIFT) & 0x8000))
            SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, (LPARAM)-1);
        else if (wp == VK_F10)
            SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_KEYMENU, 0);
        return 0;
    /* A right click (or the Menu key, or Shift+F10 above) asks the window
     * for its shortcut menu; a child that does not show one passes the
     * request to its parent. */
    case WM_RBUTTONUP: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ClientToScreen(h, &pt);
        SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, MAKELPARAM(pt.x, pt.y));
        return 0;
    }
    case WM_NCRBUTTONUP:
        if (wp != HTCAPTION && wp != HTSYSMENU)
            SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, lp);
        return 0;
    case WM_CONTEXTMENU:
        if ((w->style & WS_CHILD) && GetParent(h))
            SendMessageA(GetParent(h), WM_CONTEXTMENU, wp, lp);
        return 0;
    case WM_SYSCHAR:
        if (wp != VK_RETURN && wp != VK_ESCAPE && wp != VK_TAB)
            SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_KEYMENU, (LPARAM)(u8)wp);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && !w->iconic)
            SetFocus(h);
        return 0;
    case WM_MOUSEACTIVATE:
        if ((w->style & WS_CHILD) && w->parent != desktop)
            return SendMessageA(w->parent->h, WM_MOUSEACTIVATE, wp, lp);
        return MA_ACTIVATE;
    case WM_SETCURSOR: {
        if ((w->style & WS_CHILD) && w->parent != desktop && SendMessageA(w->parent->h, WM_SETCURSOR, wp, lp))
            return TRUE;
        /* the client: the class's pointer (none: the program sets it);
         * a frame: the resize arrows; elsewhere the arrow */
        LPCSTR id;
        switch ((short)LOWORD(lp)) {
        case HTCLIENT: {                /* the window under the pointer is wp's, not ours if asked by a child */
            struct wnd *t = W((HWND)wp) ? W((HWND)wp) : w;
            if (t->cls->wc.hCursor) {
                SetCursor(t->cls->wc.hCursor);
                return TRUE;
            }
            return FALSE;
        }
        case HTLEFT: case HTRIGHT: id = IDC_SIZEWE; break;
        case HTTOP: case HTBOTTOM: id = IDC_SIZENS; break;
        case HTTOPLEFT: case HTBOTTOMRIGHT: id = IDC_SIZENWSE; break;
        case HTTOPRIGHT: case HTBOTTOMLEFT: id = IDC_SIZENESW; break;
        default: id = IDC_ARROW; break;
        }
        SetCursor(LoadCursorA(NULL, id));
        return TRUE;
    }
    case WM_WINDOWPOSCHANGING: {
        /* a new size keeps within the window's tracking limits */
        WINDOWPOS *p = (WINDOWPOS *)lp;
        if (!(p->flags & SWP_NOSIZE) && has_minmax(w->style)) {
            MINMAXINFO mm;
            minmax_default(&mm);
            SendMessageA(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
            minmax_clamp(&mm, &p->cx, &p->cy);
        }
        return 0;
    }
    case WM_WINDOWPOSCHANGED: {
        /* the client area moved: WM_MOVE; then if it changed size: WM_SIZE */
        WINDOWPOS *p = (WINDOWPOS *)lp;
        if (!(p->flags & 0x1000))           /* SWP_NOCLIENTMOVE */
            SendMessageA(h, WM_MOVE, 0, MAKELPARAM(w->cr.left - w->parent->cr.left, w->cr.top - w->parent->cr.top));
        if (!(p->flags & 0x800) && (w = W(h)) != NULL)  /* SWP_NOCLIENTSIZE */
            SendMessageA(h, WM_SIZE, w->iconic ? SIZE_MINIMIZED : (w->style & WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                         w->iconic ? 0 : MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
        return 0;
    }
    case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC: {
        int edit = m == WM_CTLCOLOREDIT || m == WM_CTLCOLORLISTBOX;
        SetTextColor((HDC)wp, syscolor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, syscolor(edit ? COLOR_WINDOW : COLOR_BTNFACE));
        return (LRESULT)sysbrush(edit ? COLOR_WINDOW : COLOR_BTNFACE);
    }
    case WM_GETMINMAXINFO: case WM_SHOWWINDOW: case WM_CANCELMODE:
        return 0;
    case WM_NOTIFYFORMAT:
        return lp == NF_QUERY ? NFR_ANSI : 0;
    case WM_QUERYENDSESSION: case WM_QUERYOPEN:
        return TRUE;
    case WM_GETFONT:
        return 0;
    case WM_KEYUP:
        if (wp == VK_APPS)
            SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, (LPARAM)-1);
        return 0;
    case WM_KEYDOWN: case WM_CHAR: case WM_SYSKEYUP:
        return 0;
    }
    return 0;
}

EXPORT LRESULT WINAPI CallWindowProcA(WNDPROC p, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return p ? p(h, m, wp, lp) : 0;
}

/* the desktop: its background */
static LRESULT WINAPI desktop_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, sysbrush(COLOR_BACKGROUND));
        return 1;
    }
    return DefWindowProcA(h, m, wp, lp);
}

void gdi_link(void)
{
    HMODULE g = GetModuleHandleA("GDI32.DLL");
    gdi_screen_dc = (void *)GetProcAddress(g, "W98RW_GdiScreenDC");
    gdi_set_vis = (void *)GetProcAddress(g, "W98RW_GdiSetVis");
    gdi_reset_dc = (void *)GetProcAddress(g, "W98RW_GdiResetDC");
    gdi_dc_window = (void *)GetProcAddress(g, "W98RW_GdiDCWindow");
    gdi_cursor = (void *)GetProcAddress(g, "W98RW_GdiCursor");
    gdi_cursor_shape = (void *)GetProcAddress(g, "W98RW_GdiCursorShape");
    gdi_screen_size = (void *)GetProcAddress(g, "W98RW_GdiScreenSize");
    gdi_rgn_rects = (void *)GetProcAddress(g, "W98RW_GdiRgnRects");
    gdi_fill = (void *)GetProcAddress(g, "W98RW_GdiFill");
    gdi_track_vis = (void *)GetProcAddress(g, "W98RW_GdiTrackVis");
    void (WINAPI *hook)(const volatile u32 *, void (WINAPI *)(HDC, HWND, int, const RECT *)) =
        (void *)GetProcAddress(g, "W98RW_GdiVisHook");
    if (hook)
        hook(&vis_gen, vis_refresh);
    void (WINAPI *fg)(BOOL (WINAPI *)(HWND)) = (void *)GetProcAddress(g, "W98RW_GdiForegroundHook");
    if (fg)
        fg(in_foreground);
}

/* the screen, the desktop window and the built-in classes come on first use */
void wnd_init(void)
{
    if (desktop)
        return;
    gdi_link();
    gdi_screen_size(&scr_w, &scr_h);
    register_builtin("#32769", desktop_proc, 0, 0, NULL);
    ctl_register();
    struct wnd *w = mem_alloc(sizeof *w);
    wnd_set_text(w, NULL);
    dyntab_grow(&wn_tab, 1);
    wins[0] = w;
    w->h = I2H(0);
    w->cls = cls_find("#32769");
    w->style = WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    w->proc = desktop_proc;
    first_pid = ME();
    rc_set(&w->wr, 0, 0, scr_w, scr_h);
    w->cr = w->wr;
    desktop = w;
    w->need_nc = 0;
    for (struct cls *c = classes; c; c = c->next)
        if (c->builtin && !c->wc.hCursor)
            c->wc.hCursor = LoadCursorA(NULL, strcmp_(c->name, "Edit") ? IDC_ARROW : IDC_IBEAM);  /* the text cursor over edits */
    invalidate(w, NULL, 1, 0);
    /* the desktop's depth, before DirectDraw changes it (GDI draws in
     * DirectDraw's mode then: WM_DISPLAYCHANGE compares with this) */
    HDC dc = GetDC(NULL);
    if (dc) {
        scr_bpp = GetDeviceCaps(dc, BITSPIXEL);
        ReleaseDC(NULL, dc);
    }
}

/* messages whose parameters are numbers, handles or what xsend copies:
 * safe to hand to a thread in another address space. The others (control
 * messages, WM_NOTIFY, owner draw, WM_USER to 0BFFFh) may point into the
 * sender's memory. Registered messages (0C000h up) are how programs talk
 * to each other: their parameters are passed on as numbers, as in Windows
 * (an InstallShield 3 setup broadcasts one to the dialog of its 32-bit
 * engine). */
static int xsend_ok(UINT m)
{
    switch (m) {
    case WM_CREATE: case WM_NCCREATE: case WM_DRAWITEM: case WM_MEASUREITEM: case WM_DELETEITEM:
    case WM_COMPAREITEM: case WM_NOTIFY: case WM_HELP: case WM_NEXTMENU: case WM_SIZING: case WM_MOVING:
    case WM_MDICREATE: case WM_GETDLGCODE: case WM_ASKCBFORMATNAME:
        return 0;
    }
    return m < 0xB0 || (m >= WM_KEYFIRST && m < 0x140) || (m >= WM_MOUSEFIRST && m < WM_USER) || m >= 0xC000;
}

/* USER32's own messages to windows (activation, focus, sizes, text,
 * broadcasts) do not wait for a thread that is not responding: they give
 * up at once and the answer is 0, so that one hung program does not stop
 * the desktop, the taskbar or the program that activates another window.
 * A program's own SendMessage waits as long as it takes, as in Windows. */
/* a shared procedure that is not its class's own: a subclass (COMCTL32's
 * tooltips subclass a program's window this way) that passes the message
 * on to the procedure it replaced, which may be the program's own code */
static int subclassed(struct wnd *w)
{
    return w->cls && w->proc != w->cls->wc.lpfnWndProc;
}

LRESULT wsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r = 0;
    wsend_x(w, m, wp, lp, SMTO_ABORTIFHUNG, INFINITE, &r);
    return r;
}

int wsend_x(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r)
{
    *r = 0;
    if (!w->proc)
        return 1;
    /* a window's procedure runs in the window's own thread, as in Windows.
     * One of ours for a window of another process does when the message
     * carries no pointer xsend could not copy (else it runs here): our
     * procedures may call that process's code (the dialog procedure from
     * DefDlgProc, the old procedure from a subclass), which is not in this
     * address space. */
    if (w->tid && w->tid != MET() &&
        (IS_PRIVATE(w->proc) || w->pid == ME() || xsend_ok(m) || subclassed(w)))
        return xsend(w, m, wp, lp, f, ms, r);
    *r = w->proc(w->h, m, wp, lp);
    return 1;
}

/* SendNotifyMessage, SendMessageCallback: a window of another thread
 * gets the message in its own thread, as in Windows, and the sender does
 * not wait; whatever the procedure is, since the sender is not there to
 * lend it its address space. FALSE only when no message slot was free. */
BOOL wsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    if (w->proc && w->tid && w->tid != MET()) {
        if (xsend_async(w, m, wp, lp, cb, d))
            return TRUE;
        SetLastError(ERROR_NOT_ENOUGH_QUOTA);
        return FALSE;
    }
    LRESULT r = 0;
    wsend_x(w, m, wp, lp, 0, INFINITE, &r);
    if (cb)
        cb(w->h, m, d, r);
    return TRUE;
}

/* the windows of a process (tid 0) or a thread that ended are destroyed,
 * here in the caller's thread. In another process their procedures go
 * (its memory is not ours); our own process's run here. */
#define GONE(w) (tid ? (w)->tid == tid : (w)->pid == pid)
static void end_windows(DWORD pid, DWORD tid)
{
    u8 few[256], *doomed = few;
    if (wins_top > (int)sizeof few && !(doomed = mem_alloc_raw((unsigned)wins_top)))
        doomed = few;               /* no memory: only the first ones go now */
    int top = doomed == few && wins_top > (int)sizeof few ? (int)sizeof few : wins_top;
    for (int i = 1; i < top; i++) {
        struct wnd *w = wins[i];
        doomed[i] = w && GONE(w);
        if (!doomed[i])
            continue;
        if (w->pid != ME() && IS_PRIVATE(w->proc))
            w->proc = DefWindowProcA;
        if (w->pid != ME() && w->proc == DefDlgProcA && w->nextra >= DWL_DLGPROC + 4)
            *(u32 *)(w->extra + DWL_DLGPROC) = 0;
        w->tid = MET();             /* nothing waits for the ended thread */
    }
    msg_end(pid, tid);
    for (int again = 1; again; ) {
        again = 0;
        for (int i = 1; i < top; i++) {
            struct wnd *w = wins[i];
            if (w && doomed[i] && !w->destroying &&
                (w->parent == desktop || (int)H2I(w->parent->h) >= top || !doomed[H2I(w->parent->h)])) {
                destroy_window(w->h);
                again = 1;
            }
        }
    }
    if (doomed != few)
        mem_free(doomed);
}

/* KERNEL32: process pid ends. Its windows are destroyed, its classes,
 * messages and timers go. */
EXPORT void WINAPI W98RW_UserProcessEnd(DWORD pid)
{
    if (!desktop)
        return;
    wake(0);                        /* its senders and receivers go on */
    input_process_end(pid);         /* DirectInput's exclusive keyboard or mouse */
    ddeml_end(pid, 0);              /* its DDE partners hear that it is gone */
    end_windows(pid, 0);
    pointer_recheck();
    for (struct cls **pp = &classes; *pp; ) {
        struct cls *c = *pp;
        if (c->pid == pid) {
            *pp = c->next;
            mem_free(c);
        } else {
            pp = &c->next;
        }
    }
    icons_end(pid);                 /* the icons from its EXE and DLLs */
    /* its 256-colour palette goes out of the hardware with it */
    static int (WINAPI *pal_end)(DWORD);
    if (!pal_end)
        pal_end = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiPaletteProcessEnd");
    if (pal_end && pal_end(pid))
        RedrawWindow(desktop->h, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

/* KERNEL32: thread tid ends and its process goes on. Its windows are
 * destroyed and its messages and timers go, as in Windows. */
EXPORT void WINAPI W98RW_UserThreadEnd(DWORD tid)
{
    wake(0);
    if (desktop && tid) {
        ddeml_end(0, tid);
        end_windows(0, tid);
    }
}

/* the screen is ours again (a full-screen DOS program had it): set the
 * video mode and palette again and repaint every window */
EXPORT void WINAPI W98RW_UserScreenRestored(void)
{
    wnd_init();
    void (WINAPI *restore)(void) = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiRestoreMode");
    if (restore)
        restore();
    mouse_restore();
    RedrawWindow(desktop->h, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

/* ------------------------------------------- MFC 4.2's other imports */

EXPORT HWND WINAPI WindowFromDC(HDC dc) { return gdi_dc_window(dc); }

/* help context ids: kept as a window property */
EXPORT BOOL WINAPI SetWindowContextHelpId(HWND h, DWORD id) { return SetPropA(h, "W98RW_HelpId", (HANDLE)(UINT_PTR)id); }
EXPORT DWORD WINAPI GetWindowContextHelpId(HWND h) { return (DWORD)(UINT_PTR)GetPropA(h, "W98RW_HelpId"); }

