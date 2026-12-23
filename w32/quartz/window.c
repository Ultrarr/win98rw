/* QUARTZ.DLL for win98rw: the video window (IVideoWindow, IBasicVideo).
 *
 * RenderFile makes the window a video renderer would have: an overlapped
 * window titled "ActiveMovie Window" whose client area is the picture,
 * hidden until the graph pauses or runs (AutoShow). The MCI device draws
 * the frames into it ("window handle"); the destination rectangle is the
 * whole client area unless the program sets one. Full screen mode makes it
 * a topmost popup over the screen with the picture scaled to fit (our
 * choice: no display mode change). With no video in the graph the methods
 * say E_NOINTERFACE, as a graph without a video renderer does.
 *
 * Written from the DirectShow documentation of IVideoWindow and
 * IBasicVideo.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"

#define VW(s) G(s, vw)
#define BV(s) G(s, bv)
#define NEED_VIDEO(g)            \
    do {                         \
        if (!(g)->wnd)           \
            return E_NOINTERFACE; \
    } while (0)

static void put_rect(struct graph *g, DWORD which, const RECT *r)
{
    MCI_DGV_RECT_PARMS p = { 0 };
    p.rc = *r;
    graph_mci(g, MCI_PUT, which | MCI_DGV_RECT | MCI_WAIT, &p);
    InvalidateRect(g->wnd, NULL, FALSE);
}

/* the picture scaled to fit the client area, centred */
static void fit(struct graph *g, RECT *d)
{
    RECT c;
    GetClientRect(g->wnd, &c);
    int w = g->src.right, h = g->src.bottom;
    if (w <= 0 || h <= 0)
        w = g->vw_src, h = g->vh_src;
    if (w * c.bottom > h * c.right)
        h = h * c.right / w, w = c.right;
    else
        w = w * c.bottom / h, h = c.bottom;
    SetRect(d, (c.right - w) / 2, (c.bottom - h) / 2, w, h);
}

/* a new client size: the default destination follows it */
static void sized(struct graph *g)
{
    RECT c;
    if (g->full)
        fit(g, &g->dst);
    else if (g->default_dst && GetClientRect(g->wnd, &c))
        SetRect(&g->dst, 0, 0, c.right, c.bottom);
    else
        return;
    put_rect(g, MCI_DGV_PUT_DESTINATION, &g->dst);
}

static LRESULT CALLBACK video_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    struct graph *g = (struct graph *)GetWindowLongA(w, GWL_USERDATA);
    if (!g)
        return DefWindowProcA(w, m, wp, lp);
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST)) {
        if (g->drain) {
            PostMessageA(g->drain, m, wp, lp);
            return 0;
        }
        return DefWindowProcA(w, m, wp, lp);
    }
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT c, d = { g->dst.left, g->dst.top, g->dst.left + g->dst.right, g->dst.top + g->dst.bottom };
        GetClientRect(w, &c);
        HBRUSH b = CreateSolidBrush(g->border);
        RECT parts[4] = {
            { c.left, c.top, c.right, d.top }, { c.left, d.bottom, c.right, c.bottom },
            { c.left, d.top, d.left, d.bottom }, { d.right, d.top, c.right, d.bottom },
        };
        for (int i = 0; i < 4; i++)
            if (parts[i].right > parts[i].left && parts[i].bottom > parts[i].top)
                FillRect(dc, &parts[i], b);
        DeleteObject(b);
        MCI_DGV_UPDATE_PARMS u = { 0 };
        u.hDC = dc;
        graph_mci(g, MCI_UPDATE, MCI_DGV_UPDATE_HDC | MCI_WAIT, &u);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_SIZE:
        sized(g);
        return 0;
    case WM_SETCURSOR:
        if (g->cursor_hidden && LOWORD(lp) == HTCLIENT) {
            SetCursor(NULL);
            return TRUE;
        }
        break;
    case WM_CLOSE:                  /* the user closed it: hide it and say so */
        ShowWindow(w, SW_HIDE);
        graph_event(g, EC_USERABORT, 0, 0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

HRESULT window_create(struct graph *g)
{
    static int registered;
    if (!registered) {
        WNDCLASSA c = { 0 };
        c.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        c.lpfnWndProc = video_proc;
        c.hInstance = qz_module;
        c.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
        c.lpszClassName = "VideoRenderer";
        if (!RegisterClassA(&c))
            return E_FAIL;
        registered = 1;
    }
    g->style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    RECT r = { 0, 0, g->vw_src, g->vh_src };
    AdjustWindowRectEx(&r, (DWORD)g->style, FALSE, 0);
    g->wnd = CreateWindowExA(0, "VideoRenderer", "ActiveMovie Window", (DWORD)g->style, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, qz_module, NULL);
    if (!g->wnd)
        return E_FAIL;
    SetRect(&g->src, 0, 0, g->vw_src, g->vh_src);
    SetWindowLongA(g->wnd, GWL_USERDATA, (LONG)g);
    MCI_DGV_WINDOW_PARMSA p = { 0 };
    p.hWnd = g->wnd;
    graph_mci(g, MCI_WINDOW, MCI_DGV_WINDOW_HWND | MCI_WAIT, &p);
    sized(g);
    return S_OK;
}

void window_show(struct graph *g)
{
    if (g->wnd && !IsWindowVisible(g->wnd)) {
        ShowWindow(g->wnd, SW_SHOWNORMAL);
        UpdateWindow(g->wnd);
    }
}

void window_destroy(struct graph *g)
{
    if (g->wnd) {
        SetWindowLongA(g->wnd, GWL_USERDATA, 0);
        DestroyWindow(g->wnd);
        g->wnd = NULL;
    }
}

/* the window's rectangle in its parent's client area (or on the screen) */
static void win_rect(struct graph *g, RECT *r)
{
    GetWindowRect(g->wnd, r);
    HWND p = GetParent(g->wnd);
    if (p && GetWindowLongA(g->wnd, GWL_STYLE) & WS_CHILD) {
        POINT a = { r->left, r->top }, b = { r->right, r->bottom };
        ScreenToClient(p, &a);
        ScreenToClient(p, &b);
        SetRect(r, a.x, a.y, b.x, b.y);
    }
}

static HRESULT move(struct graph *g, long l, long t, long w, long h)
{
    if (w < 0 || h < 0)
        return E_INVALIDARG;
    MoveWindow(g->wnd, (int)l, (int)t, (int)w, (int)h, TRUE);
    return S_OK;
}

static HRESULT get_long(struct graph *g, LONG *out, long v)
{
    if (!out)
        return E_POINTER;
    NEED_VIDEO(g);
    *out = v;
    return S_OK;
}

/* ------------------------------------------------------------ IVideoWindow */

static HRESULT WINAPI vw_qi(IVideoWindow *s, REFIID i, void **o) { return IGraphBuilder_QueryInterface(&VW(s)->gb, i, o); }
static ULONG WINAPI vw_addref(IVideoWindow *s) { return IGraphBuilder_AddRef(&VW(s)->gb); }
static ULONG WINAPI vw_release(IVideoWindow *s) { return IGraphBuilder_Release(&VW(s)->gb); }

static HRESULT WINAPI vw_put_caption(IVideoWindow *s, BSTR t)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    char a[256] = "";
    if (t)
        WideCharToMultiByte(CP_ACP, 0, t, -1, a, sizeof a, NULL, NULL);
    SetWindowTextA(g->wnd, a);
    return S_OK;
}
/* a BSTR needs OLEAUT32's allocator, which the system does not have */
static HRESULT WINAPI vw_get_caption(IVideoWindow *s, BSTR *t)
{
    if (!t)
        return E_POINTER;
    *t = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI vw_put_style(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (v & (WS_DISABLED | WS_ICONIC | WS_MAXIMIZE | WS_HSCROLL | WS_VSCROLL))
        return E_INVALIDARG;
    g->style = v;
    LONG vis = GetWindowLongA(g->wnd, GWL_STYLE) & WS_VISIBLE;
    SetWindowLongA(g->wnd, GWL_STYLE, (v & ~WS_VISIBLE) | vis);
    SetWindowPos(g->wnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return S_OK;
}
static HRESULT WINAPI vw_get_style(IVideoWindow *s, LONG *v)
{
    struct graph *g = VW(s);
    return get_long(g, v, g->wnd ? GetWindowLongA(g->wnd, GWL_STYLE) : 0);
}
static HRESULT WINAPI vw_put_exstyle(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    g->exstyle = v;
    SetWindowLongA(g->wnd, GWL_EXSTYLE, v);
    return S_OK;
}
static HRESULT WINAPI vw_get_exstyle(IVideoWindow *s, LONG *v)
{
    struct graph *g = VW(s);
    return get_long(g, v, g->wnd ? GetWindowLongA(g->wnd, GWL_EXSTYLE) : 0);
}
static HRESULT WINAPI vw_put_autoshow(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    g->auto_show = v != OAFALSE;
    return S_OK;
}
static HRESULT WINAPI vw_get_autoshow(IVideoWindow *s, LONG *v)
{
    struct graph *g = VW(s);
    return get_long(g, v, g->auto_show ? OATRUE : OAFALSE);
}
static HRESULT WINAPI vw_put_state(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    ShowWindow(g->wnd, (int)v);
    return S_OK;
}
static HRESULT WINAPI vw_get_state(IVideoWindow *s, LONG *v)
{
    struct graph *g = VW(s);
    return get_long(g, v, !g->wnd ? 0 : !IsWindowVisible(g->wnd) ? SW_HIDE : IsIconic(g->wnd) ? SW_MINIMIZE
                                                                      : IsZoomed(g->wnd) ? SW_MAXIMIZE : SW_SHOW);
}
static HRESULT WINAPI vw_put_palette(IVideoWindow *s, LONG v)
{
    NEED_VIDEO(VW(s));
    return S_OK;
}
static HRESULT WINAPI vw_get_palette(IVideoWindow *s, LONG *v) { return get_long(VW(s), v, OAFALSE); }
static HRESULT WINAPI vw_put_visible(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (v != OATRUE && v != OAFALSE)
        return E_INVALIDARG;
    ShowWindow(g->wnd, v ? SW_SHOW : SW_HIDE);
    if (v)
        UpdateWindow(g->wnd);
    return S_OK;
}
static HRESULT WINAPI vw_get_visible(IVideoWindow *s, LONG *v)
{
    struct graph *g = VW(s);
    return get_long(g, v, g->wnd && IsWindowVisible(g->wnd) ? OATRUE : OAFALSE);
}

#define EDGE(name, expr_get, l, t, w, h)                                       \
    static HRESULT WINAPI vw_put_##name(IVideoWindow *s, LONG v)               \
    {                                                                          \
        struct graph *g = VW(s);                                               \
        NEED_VIDEO(g);                                                         \
        RECT r;                                                                \
        win_rect(g, &r);                                                       \
        return move(g, l, t, w, h);                                            \
    }                                                                          \
    static HRESULT WINAPI vw_get_##name(IVideoWindow *s, LONG *v)              \
    {                                                                          \
        struct graph *g = VW(s);                                               \
        RECT r = { 0 };                                                        \
        if (g->wnd)                                                            \
            win_rect(g, &r);                                                   \
        return get_long(g, v, expr_get);                                       \
    }
EDGE(left, r.left, v, r.top, r.right - r.left, r.bottom - r.top)
EDGE(top, r.top, r.left, v, r.right - r.left, r.bottom - r.top)
EDGE(width, r.right - r.left, r.left, r.top, v, r.bottom - r.top)
EDGE(height, r.bottom - r.top, r.left, r.top, r.right - r.left, v)

static HRESULT WINAPI vw_put_owner(IVideoWindow *s, OAHWND o)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (o && !IsWindow((HWND)o))
        return E_INVALIDARG;
    g->owner = (HWND)o;
    SetParent(g->wnd, g->owner);
    return S_OK;
}
static HRESULT WINAPI vw_get_owner(IVideoWindow *s, OAHWND *o)
{
    struct graph *g = VW(s);
    if (!o)
        return E_POINTER;
    NEED_VIDEO(g);
    *o = (OAHWND)g->owner;
    return S_OK;
}
static HRESULT WINAPI vw_put_drain(IVideoWindow *s, OAHWND o)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    g->drain = (HWND)o;
    return S_OK;
}
static HRESULT WINAPI vw_get_drain(IVideoWindow *s, OAHWND *o)
{
    struct graph *g = VW(s);
    if (!o)
        return E_POINTER;
    NEED_VIDEO(g);
    *o = (OAHWND)g->drain;
    return S_OK;
}
static HRESULT WINAPI vw_get_border(IVideoWindow *s, LONG *c) { return get_long(VW(s), c, (LONG)VW(s)->border); }
static HRESULT WINAPI vw_put_border(IVideoWindow *s, LONG c)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    g->border = (COLORREF)c;
    InvalidateRect(g->wnd, NULL, FALSE);
    return S_OK;
}
static HRESULT WINAPI vw_get_full(IVideoWindow *s, LONG *v) { return get_long(VW(s), v, VW(s)->full ? OATRUE : OAFALSE); }

static HRESULT WINAPI vw_put_full(IVideoWindow *s, LONG v)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (!v == !g->full)
        return S_OK;
    if (v) {
        win_rect(g, &g->keep_rect);
        g->keep_style = GetWindowLongA(g->wnd, GWL_STYLE);
        g->keep_owner = GetParent(g->wnd);
        g->full = 1;
        SetParent(g->wnd, NULL);
        SetWindowLongA(g->wnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g->wnd, HWND_TOPMOST, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        sized(g);
    } else {
        g->full = 0;
        SetWindowLongA(g->wnd, GWL_STYLE, g->keep_style);
        SetWindowPos(g->wnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetParent(g->wnd, g->keep_owner);       /* as a child it could not leave the topmost ones */
        SetWindowPos(g->wnd, HWND_TOP, g->keep_rect.left, g->keep_rect.top,
                     g->keep_rect.right - g->keep_rect.left, g->keep_rect.bottom - g->keep_rect.top,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE);
        if (!g->default_dst)
            put_rect(g, MCI_DGV_PUT_DESTINATION, &g->dst);
        sized(g);
    }
    InvalidateRect(g->wnd, NULL, FALSE);
    return S_OK;
}
static HRESULT WINAPI vw_foreground(IVideoWindow *s, LONG focus)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (focus != OATRUE && focus != OAFALSE)
        return E_INVALIDARG;
    BringWindowToTop(g->wnd);
    if (focus)
        SetFocus(g->wnd);
    return S_OK;
}
static HRESULT WINAPI vw_notify_owner(IVideoWindow *s, OAHWND w, LONG m, LONG_PTR wp, LONG_PTR lp)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    if (m == WM_PALETTECHANGED || m == WM_QUERYNEWPALETTE || m == WM_DISPLAYCHANGE || m == WM_SYSCOLORCHANGE)
        InvalidateRect(g->wnd, NULL, FALSE);
    return S_OK;
}
static HRESULT WINAPI vw_set_pos(IVideoWindow *s, LONG l, LONG t, LONG w, LONG h)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    return move(g, l, t, w, h);
}
static HRESULT WINAPI vw_get_pos(IVideoWindow *s, LONG *l, LONG *t, LONG *w, LONG *h)
{
    struct graph *g = VW(s);
    if (!l || !t || !w || !h)
        return E_POINTER;
    NEED_VIDEO(g);
    RECT r;
    win_rect(g, &r);
    *l = r.left, *t = r.top, *w = r.right - r.left, *h = r.bottom - r.top;
    return S_OK;
}
static HRESULT WINAPI vw_ideal(IVideoWindow *s, LONG *w, LONG *h)
{
    struct graph *g = VW(s);
    if (!w || !h)
        return E_POINTER;
    NEED_VIDEO(g);
    *w = g->vw_src, *h = g->vh_src;
    return S_OK;
}
static HRESULT WINAPI vw_restore_pos(IVideoWindow *s, LONG *l, LONG *t, LONG *w, LONG *h)
{
    struct graph *g = VW(s);
    if (g->full && l && t && w && h) {
        RECT r = g->keep_rect;
        *l = r.left, *t = r.top, *w = r.right - r.left, *h = r.bottom - r.top;
        return S_OK;
    }
    return vw_get_pos(s, l, t, w, h);
}
static HRESULT WINAPI vw_hide_cursor(IVideoWindow *s, LONG h)
{
    struct graph *g = VW(s);
    NEED_VIDEO(g);
    g->cursor_hidden = h != OAFALSE;
    return S_OK;
}
static HRESULT WINAPI vw_cursor_hidden(IVideoWindow *s, LONG *h) { return get_long(VW(s), h, VW(s)->cursor_hidden ? OATRUE : OAFALSE); }

const IVideoWindowVtbl vw_vtbl = {
    vw_qi, vw_addref, vw_release,
    .GetTypeInfoCount = (HRESULT(WINAPI *)(IVideoWindow *, UINT *))disp_count,
    .GetTypeInfo = (HRESULT(WINAPI *)(IVideoWindow *, UINT, LCID, ITypeInfo **))disp_info,
    .GetIDsOfNames = (HRESULT(WINAPI *)(IVideoWindow *, REFIID, LPOLESTR *, UINT, LCID, DISPID *))disp_ids,
    .Invoke = (HRESULT(WINAPI *)(IVideoWindow *, DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *,
                                 UINT *))disp_invoke,
    .put_Caption = vw_put_caption, .get_Caption = vw_get_caption, .put_WindowStyle = vw_put_style,
    .get_WindowStyle = vw_get_style, .put_WindowStyleEx = vw_put_exstyle, .get_WindowStyleEx = vw_get_exstyle,
    .put_AutoShow = vw_put_autoshow, .get_AutoShow = vw_get_autoshow, .put_WindowState = vw_put_state,
    .get_WindowState = vw_get_state, .put_BackgroundPalette = vw_put_palette,
    .get_BackgroundPalette = vw_get_palette, .put_Visible = vw_put_visible, .get_Visible = vw_get_visible,
    .put_Left = vw_put_left, .get_Left = vw_get_left, .put_Width = vw_put_width, .get_Width = vw_get_width,
    .put_Top = vw_put_top, .get_Top = vw_get_top, .put_Height = vw_put_height, .get_Height = vw_get_height,
    .put_Owner = vw_put_owner, .get_Owner = vw_get_owner, .put_MessageDrain = vw_put_drain,
    .get_MessageDrain = vw_get_drain, .get_BorderColor = vw_get_border, .put_BorderColor = vw_put_border,
    .get_FullScreenMode = vw_get_full, .put_FullScreenMode = vw_put_full, .SetWindowForeground = vw_foreground,
    .NotifyOwnerMessage = vw_notify_owner, .SetWindowPosition = vw_set_pos, .GetWindowPosition = vw_get_pos,
    .GetMinIdealImageSize = vw_ideal, .GetMaxIdealImageSize = vw_ideal, .GetRestorePosition = vw_restore_pos,
    .HideCursor = vw_hide_cursor, .IsCursorHidden = vw_cursor_hidden,
};

/* ------------------------------------------------------------- IBasicVideo */

static HRESULT WINAPI bv_qi(IBasicVideo *s, REFIID i, void **o) { return IGraphBuilder_QueryInterface(&BV(s)->gb, i, o); }
static ULONG WINAPI bv_addref(IBasicVideo *s) { return IGraphBuilder_AddRef(&BV(s)->gb); }
static ULONG WINAPI bv_release(IBasicVideo *s) { return IGraphBuilder_Release(&BV(s)->gb); }

static HRESULT WINAPI bv_frame_time(IBasicVideo *s, REFTIME *t)
{
    struct graph *g = BV(s);
    if (!t)
        return E_POINTER;
    NEED_VIDEO(g);
    *t = g->frame_us / 1000000.0;
    return S_OK;
}
static HRESULT WINAPI bv_zero(IBasicVideo *s, LONG *v) { return get_long(BV(s), v, 0); }
static HRESULT WINAPI bv_width(IBasicVideo *s, LONG *v) { return get_long(BV(s), v, BV(s)->vw_src); }
static HRESULT WINAPI bv_height(IBasicVideo *s, LONG *v) { return get_long(BV(s), v, BV(s)->vh_src); }

/* the source rectangle: inside the picture, not empty */
static HRESULT set_src(struct graph *g, RECT r)
{
    NEED_VIDEO(g);
    if (r.left < 0 || r.top < 0 || r.right <= 0 || r.bottom <= 0 || r.left + r.right > g->vw_src ||
        r.top + r.bottom > g->vh_src)
        return E_INVALIDARG;
    g->src = r;
    g->default_src = r.left == 0 && r.top == 0 && r.right == g->vw_src && r.bottom == g->vh_src;
    put_rect(g, MCI_DGV_PUT_SOURCE, &g->src);
    if (g->full)
        sized(g);
    return S_OK;
}
static HRESULT set_dst(struct graph *g, RECT r)
{
    NEED_VIDEO(g);
    if (r.right <= 0 || r.bottom <= 0)
        return E_INVALIDARG;
    g->dst = r;
    g->default_dst = 0;
    put_rect(g, MCI_DGV_PUT_DESTINATION, &g->dst);
    return S_OK;
}

#define SIDE(name, rect, setter, field)                                         \
    static HRESULT WINAPI bv_put_##name(IBasicVideo *s, LONG v)                 \
    {                                                                           \
        RECT r = BV(s)->rect;                                                   \
        r.field = v;                                                            \
        return setter(BV(s), r);                                                \
    }                                                                           \
    static HRESULT WINAPI bv_get_##name(IBasicVideo *s, LONG *v) { return get_long(BV(s), v, BV(s)->rect.field); }
SIDE(src_left, src, set_src, left)
SIDE(src_top, src, set_src, top)
SIDE(src_width, src, set_src, right)
SIDE(src_height, src, set_src, bottom)
SIDE(dst_left, dst, set_dst, left)
SIDE(dst_top, dst, set_dst, top)
SIDE(dst_width, dst, set_dst, right)
SIDE(dst_height, dst, set_dst, bottom)

static HRESULT WINAPI bv_set_src(IBasicVideo *s, LONG l, LONG t, LONG w, LONG h)
{
    RECT r = { l, t, w, h };
    return set_src(BV(s), r);
}
static HRESULT get4(struct graph *g, const RECT *r, LONG *l, LONG *t, LONG *w, LONG *h)
{
    if (!l || !t || !w || !h)
        return E_POINTER;
    NEED_VIDEO(g);
    *l = r->left, *t = r->top, *w = r->right, *h = r->bottom;
    return S_OK;
}
static HRESULT WINAPI bv_get_src(IBasicVideo *s, LONG *l, LONG *t, LONG *w, LONG *h) { return get4(BV(s), &BV(s)->src, l, t, w, h); }
static HRESULT WINAPI bv_default_src(IBasicVideo *s)
{
    struct graph *g = BV(s);
    RECT r = { 0, 0, g->vw_src, g->vh_src };
    return set_src(g, r);
}
static HRESULT WINAPI bv_set_dst(IBasicVideo *s, LONG l, LONG t, LONG w, LONG h)
{
    RECT r = { l, t, w, h };
    return set_dst(BV(s), r);
}
static HRESULT WINAPI bv_get_dst(IBasicVideo *s, LONG *l, LONG *t, LONG *w, LONG *h) { return get4(BV(s), &BV(s)->dst, l, t, w, h); }
static HRESULT WINAPI bv_default_dst(IBasicVideo *s)
{
    struct graph *g = BV(s);
    NEED_VIDEO(g);
    g->default_dst = 1;
    sized(g);
    return S_OK;
}
static HRESULT WINAPI bv_size(IBasicVideo *s, LONG *w, LONG *h)
{
    struct graph *g = BV(s);
    if (!w || !h)
        return E_POINTER;
    NEED_VIDEO(g);
    *w = g->vw_src, *h = g->vh_src;
    return S_OK;
}
static HRESULT WINAPI bv_palette(IBasicVideo *s, LONG first, LONG n, LONG *got, LONG *pal)
{
    NEED_VIDEO(BV(s));
    if (got)
        *got = 0;
    return VFW_E_NO_PALETTE_AVAILABLE;
}

/* The frame the device shows, as a packed 32-bit DIB (our choice of
 * format): BITMAPINFOHEADER and the bottom-up rows. */
static HRESULT WINAPI bv_image(IBasicVideo *s, LONG *size, LONG *img)
{
    struct graph *g = BV(s);
    if (!size)
        return E_POINTER;
    NEED_VIDEO(g);
    int w = g->src.right, h = g->src.bottom;
    LONG need = (LONG)sizeof(BITMAPINFOHEADER) + w * h * 4;
    if (!img) {
        *size = need;
        return S_OK;
    }
    if (*size < need)
        return E_OUTOFMEMORY;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)img;
    memset(bh, 0, sizeof *bh);
    bh->biSize = sizeof *bh;
    bh->biWidth = w;
    bh->biHeight = h;
    bh->biPlanes = 1;
    bh->biBitCount = 32;
    bh->biCompression = BI_RGB;
    bh->biSizeImage = (DWORD)(w * h * 4);
    void *bits;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(dc, (BITMAPINFO *)bh, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm) {
        DeleteDC(dc);
        return E_OUTOFMEMORY;
    }
    HGDIOBJ old = SelectObject(dc, bm);
    MCI_DGV_UPDATE_PARMS u = { 0 };
    u.hDC = dc;
    SetRect(&u.rc, 0, 0, w, h);
    graph_mci(g, MCI_UPDATE, MCI_DGV_UPDATE_HDC | MCI_DGV_RECT | MCI_WAIT, &u);
    GdiFlush();
    memcpy(bh + 1, bits, bh->biSizeImage);
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    *size = need;
    return S_OK;
}
static HRESULT WINAPI bv_using_src(IBasicVideo *s)
{
    NEED_VIDEO(BV(s));
    return BV(s)->default_src ? S_OK : S_FALSE;
}
static HRESULT WINAPI bv_using_dst(IBasicVideo *s)
{
    NEED_VIDEO(BV(s));
    return BV(s)->default_dst ? S_OK : S_FALSE;
}

const IBasicVideoVtbl bv_vtbl = {
    bv_qi, bv_addref, bv_release,
    .GetTypeInfoCount = (HRESULT(WINAPI *)(IBasicVideo *, UINT *))disp_count,
    .GetTypeInfo = (HRESULT(WINAPI *)(IBasicVideo *, UINT, LCID, ITypeInfo **))disp_info,
    .GetIDsOfNames = (HRESULT(WINAPI *)(IBasicVideo *, REFIID, LPOLESTR *, UINT, LCID, DISPID *))disp_ids,
    .Invoke = (HRESULT(WINAPI *)(IBasicVideo *, DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *,
                                 UINT *))disp_invoke,
    .get_AvgTimePerFrame = bv_frame_time, .get_BitRate = bv_zero, .get_BitErrorRate = bv_zero,
    .get_VideoWidth = bv_width, .get_VideoHeight = bv_height,
    .put_SourceLeft = bv_put_src_left, .get_SourceLeft = bv_get_src_left,
    .put_SourceWidth = bv_put_src_width, .get_SourceWidth = bv_get_src_width,
    .put_SourceTop = bv_put_src_top, .get_SourceTop = bv_get_src_top,
    .put_SourceHeight = bv_put_src_height, .get_SourceHeight = bv_get_src_height,
    .put_DestinationLeft = bv_put_dst_left, .get_DestinationLeft = bv_get_dst_left,
    .put_DestinationWidth = bv_put_dst_width, .get_DestinationWidth = bv_get_dst_width,
    .put_DestinationTop = bv_put_dst_top, .get_DestinationTop = bv_get_dst_top,
    .put_DestinationHeight = bv_put_dst_height, .get_DestinationHeight = bv_get_dst_height,
    .SetSourcePosition = bv_set_src, .GetSourcePosition = bv_get_src, .SetDefaultSourcePosition = bv_default_src,
    .SetDestinationPosition = bv_set_dst, .GetDestinationPosition = bv_get_dst,
    .SetDefaultDestinationPosition = bv_default_dst, .GetVideoSize = bv_size,
    .GetVideoPaletteEntries = bv_palette, .GetCurrentImage = bv_image, .IsUsingDefaultSource = bv_using_src,
    .IsUsingDefaultDestination = bv_using_dst,
};
