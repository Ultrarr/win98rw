/* USER32.DLL for win98rw: scroll bars, both the ones in a window's frame
 * (WS_VSCROLL, WS_HSCROLL) and the SCROLLBAR control. One bar is two arrow
 * buttons and a track with a thumb; clicking sends WM_VSCROLL/WM_HSCROLL
 * with SB_LINE*, SB_PAGE* or SB_THUMBTRACK/SB_THUMBPOSITION, repeating
 * while the button is held.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define SBW 16

static SCROLLINFO *info(struct wnd *w, int bar)
{
    SCROLLINFO *s = &w->sbi[bar == SB_VERT ? 1 : 0];
    if (!s->cbSize) {
        s->cbSize = sizeof *s;
        s->nMax = bar == SB_CTL ? 0 : 100;
    }
    return s;
}

static int vertical(struct wnd *w, int bar)
{
    return bar == SB_VERT || (bar == SB_CTL && (w->style & SBS_VERT));
}

/* the bar in screen coordinates */
static int bar_rect(struct wnd *w, int bar, RECT *r)
{
    switch (bar) {
    case SB_VERT:
        if (!(w->style & WS_VSCROLL)) return 0;
        rc_set(r, w->cr.right, w->cr.top, w->cr.right + SBW, w->cr.bottom);
        return 1;
    case SB_HORZ:
        if (!(w->style & WS_HSCROLL)) return 0;
        rc_set(r, w->cr.left, w->cr.bottom, w->cr.right, w->cr.bottom + SBW);
        return 1;
    case SB_CTL:
        *r = w->cr;
        return 1;
    }
    return 0;
}

/* along the bar's axis: arrow size, thumb start and end (absolute screen
 * coordinates); thumb start == end when there is nothing to scroll */
struct geo { RECT r; int vert, a0, a1, len, arrow, t0, t1; };

static int range(const SCROLLINFO *s)
{
    return s->nMax - s->nMin - imax((int)s->nPage - 1, 0);
}

static void geometry(struct wnd *w, int bar, struct geo *g, int pos)
{
    SCROLLINFO *s = info(w, bar);
    g->vert = vertical(w, bar);
    g->a0 = g->vert ? g->r.top : g->r.left;
    g->a1 = g->vert ? g->r.bottom : g->r.right;
    g->len = g->a1 - g->a0;
    int thick = g->vert ? g->r.right - g->r.left : g->r.bottom - g->r.top;
    g->arrow = imin(thick, g->len / 2);
    int track = g->len - 2 * g->arrow;
    int rg = range(s);
    if (rg <= 0 || track < 8 || (w->style & WS_DISABLED)) {
        g->t0 = g->t1 = g->a0 + g->arrow;
        return;
    }
    int th = s->nPage ? (int)((u64)track * s->nPage / (u32)(s->nMax - s->nMin + 1)) : thick;
    th = imax(th, 8);
    th = imin(th, track);
    int p = imax(imin(pos, s->nMin + rg), s->nMin) - s->nMin;
    g->t0 = g->a0 + g->arrow + (int)((u64)(track - th) * (u32)p / (u32)rg);
    g->t1 = g->t0 + th;
}

static void arrow_glyph(HDC dc, const RECT *r, int dir, int enabled, int pressed)
{
    /* dir: 0 up, 1 down, 2 left, 3 right; a triangle of 4 rows */
    int cx = (r->left + r->right) / 2 + pressed, cy = (r->top + r->bottom) / 2 + pressed;
    HBRUSH b = sysbrush(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT);
    for (int i = 0; i < 4; i++) {
        RECT l;
        int k = dir == 0 || dir == 2 ? i : 3 - i;
        if (dir < 2)
            rc_set(&l, cx - k, cy - 2 + i, cx + k + 1, cy - 1 + i);
        else
            rc_set(&l, cx - 2 + i, cy - k, cx - 1 + i, cy + k + 1);
        FillRect(dc, &l, b);
    }
}

static int pressed_part = -1;       /* while tracking: which part looks pressed */
static struct wnd *pressed_w;
static int pressed_bar;

static void paint_geo(struct wnd *w, int bar, HDC dc, struct geo *g, int ox, int oy)
{
    RECT a1 = g->r, a2 = g->r, tr = g->r, th = g->r;
    if (g->vert) {
        a1.bottom = a1.top + g->arrow; a2.top = a2.bottom - g->arrow;
        tr.top = a1.bottom; tr.bottom = a2.top;
        th.top = g->t0; th.bottom = g->t1;
    } else {
        a1.right = a1.left + g->arrow; a2.left = a2.right - g->arrow;
        tr.left = a1.right; tr.right = a2.left;
        th.left = g->t0; th.right = g->t1;
    }
    rc_off(&a1, -ox, -oy); rc_off(&a2, -ox, -oy); rc_off(&tr, -ox, -oy); rc_off(&th, -ox, -oy);
    int en = g->t1 > g->t0;
    int pp = (pressed_w == w && pressed_bar == bar) ? pressed_part : -1;
    FillRect(dc, &tr, sysbrush(COLOR_SCROLLBAR));
    if (!rc_empty(&a1)) {
        draw_button_face(dc, &a1, pp == SB_LINEUP, 0);
        arrow_glyph(dc, &a1, g->vert ? 0 : 2, en, pp == SB_LINEUP);
    }
    if (!rc_empty(&a2)) {
        draw_button_face(dc, &a2, pp == SB_LINEDOWN, 0);
        arrow_glyph(dc, &a2, g->vert ? 1 : 3, en, pp == SB_LINEDOWN);
    }
    if (en)
        draw_button_face(dc, &th, 0, 0);
}

void sb_paint(struct wnd *w, int bar)
{
    struct geo g;
    if (!visible_chain(w) || !bar_rect(w, bar, &g.r) || rc_empty(&g.r))
        return;
    SCROLLINFO *s = info(w, bar);
    geometry(w, bar, &g, pressed_w == w && pressed_bar == bar && pressed_part == SB_THUMBTRACK ? s->nTrackPos : s->nPos);
    int client = bar == SB_CTL;
    HDC dc = dc_for(w, client, NULL);
    gdi_cursor(mouse_x, mouse_y, 0);
    int ox = client ? w->cr.left : w->wr.left, oy = client ? w->cr.top : w->wr.top;
    paint_geo(w, bar, dc, &g, ox, oy);
    DeleteDC(dc);
}

static void notify(struct wnd *w, int bar, int code, int pos)
{
    UINT m = vertical(w, bar) ? WM_VSCROLL : WM_HSCROLL;
    if (bar == SB_CTL) {
        if (w->parent && w->parent != desktop)
            SendMessageA(w->parent->h, m, MAKEWPARAM(code, pos), (LPARAM)w->h);
    } else
        SendMessageA(w->h, m, MAKEWPARAM(code, pos), 0);
}

static int part_at(struct geo *g, int x, int y)
{
    POINT p = { x, y };
    if (!PtInRect(&g->r, p))
        return -1;
    int v = g->vert ? y : x;
    if (v < g->a0 + g->arrow) return SB_LINEUP;
    if (v >= g->a1 - g->arrow) return SB_LINEDOWN;
    if (g->t1 <= g->t0) return -1;
    if (v < g->t0) return SB_PAGEUP;
    if (v >= g->t1) return SB_PAGEDOWN;
    return SB_THUMBTRACK;
}

void sb_track(struct wnd *w, int bar, int x, int y)
{
    struct geo g;
    HWND h = w->h;
    if (!bar_rect(w, bar, &g.r) || (w->style & WS_DISABLED))
        return;
    SCROLLINFO *s = info(w, bar);
    geometry(w, bar, &g, s->nPos);
    int part = part_at(&g, x, y);
    if (part < 0)
        return;
    pressed_w = w; pressed_bar = bar; pressed_part = part;
    int grab = (g.vert ? y : x) - g.t0;
    s->nTrackPos = s->nPos;
    sb_paint(w, bar);
    if (part != SB_THUMBTRACK)
        notify(w, bar, part, 0);
    DWORD next = GetTickCount() + 400;
    for (;;) {
        int b = mouse_hold(&x, &y);
        if (!W(h))
            break;
        if (!(b & 1))
            break;
        if (part == SB_THUMBTRACK) {
            int track = g.len - 2 * g.arrow - (g.t1 - g.t0);
            int v = (g.vert ? y : x) - grab - (g.a0 + g.arrow);
            int rg = range(s);
            int pos = track > 0 ? s->nMin + (int)((s64)imax(imin(v, track), 0) * rg / track) : s->nPos;
            if (pos != s->nTrackPos) {
                s->nTrackPos = pos;
                notify(w, bar, SB_THUMBTRACK, pos);
                sb_paint(w, bar);
            }
        } else if ((int)(GetTickCount() - next) >= 0) {
            geometry(w, bar, &g, s->nPos);
            int now = part_at(&g, x, y);
            if (now == part)
                notify(w, bar, part, 0);
            next = GetTickCount() + 50;
        }
        process_paints();
    }
    mouse_release();
    pressed_w = NULL; pressed_part = -1;
    if (!W(h))
        return;
    if (part == SB_THUMBTRACK)
        notify(w, bar, SB_THUMBPOSITION, s->nTrackPos);
    notify(w, bar, SB_ENDSCROLL, 0);
    sb_paint(w, bar);
}

/* ---------------------------------------------------------------- the API */

static struct wnd *bar_window(HWND h, int bar)
{
    struct wnd *w = W(h);
    if (!w || bar < SB_HORZ || bar > SB_CTL)
        return NULL;
    return w;
}

EXPORT int WINAPI SetScrollInfo(HWND h, int bar, LPCSCROLLINFO si, BOOL redraw)
{
    struct wnd *w = bar_window(h, bar);
    if (!w || !si)
        return 0;
    SCROLLINFO *s = info(w, bar);
    if (si->fMask & SIF_RANGE) { s->nMin = si->nMin; s->nMax = si->nMax; }
    if (si->fMask & SIF_PAGE) s->nPage = si->nPage;
    if (si->fMask & SIF_POS) s->nPos = si->nPos;
    if ((int)s->nPage > s->nMax - s->nMin + 1) s->nPage = (UINT)imax(s->nMax - s->nMin + 1, 0);
    int rg = range(s);
    if (s->nPos > s->nMin + imax(rg, 0)) s->nPos = s->nMin + imax(rg, 0);
    if (s->nPos < s->nMin) s->nPos = s->nMin;
    if (redraw)
        sb_paint(w, bar);
    return s->nPos;
}

EXPORT BOOL WINAPI GetScrollInfo(HWND h, int bar, LPSCROLLINFO si)
{
    struct wnd *w = bar_window(h, bar);
    if (!w || !si)
        return FALSE;
    SCROLLINFO *s = info(w, bar);
    if (si->fMask & SIF_RANGE) { si->nMin = s->nMin; si->nMax = s->nMax; }
    if (si->fMask & SIF_PAGE) si->nPage = s->nPage;
    if (si->fMask & SIF_POS) si->nPos = s->nPos;
    if (si->fMask & SIF_TRACKPOS) si->nTrackPos = s->nTrackPos;
    return TRUE;
}

EXPORT int WINAPI SetScrollPos(HWND h, int bar, int pos, BOOL redraw)
{
    struct wnd *w = bar_window(h, bar);
    if (!w)
        return 0;
    int old = info(w, bar)->nPos;
    SCROLLINFO si = { sizeof si, SIF_POS, 0, 0, 0, pos, 0 };
    SetScrollInfo(h, bar, &si, redraw);
    return old;
}

EXPORT int WINAPI GetScrollPos(HWND h, int bar)
{
    struct wnd *w = bar_window(h, bar);
    return w ? info(w, bar)->nPos : 0;
}

EXPORT BOOL WINAPI SetScrollRange(HWND h, int bar, int lo, int hi, BOOL redraw)
{
    SCROLLINFO si = { sizeof si, SIF_RANGE, lo, hi, 0, 0, 0 };
    return bar_window(h, bar) && (SetScrollInfo(h, bar, &si, redraw), TRUE);
}

EXPORT BOOL WINAPI GetScrollRange(HWND h, int bar, int *lo, int *hi)
{
    struct wnd *w = bar_window(h, bar);
    if (!w)
        return FALSE;
    *lo = info(w, bar)->nMin;
    *hi = info(w, bar)->nMax;
    return TRUE;
}

EXPORT BOOL WINAPI ShowScrollBar(HWND h, int bar, BOOL show)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (bar == SB_CTL)
        return ShowWindow(h, show ? SW_SHOW : SW_HIDE), TRUE;
    DWORD bits = bar == SB_VERT ? WS_VSCROLL : bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL | WS_HSCROLL;
    DWORD ns = show ? w->style | bits : w->style & ~bits;
    if (ns != w->style) {
        w->style = ns;
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        SendMessageA(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w->cr.right - w->cr.left, w->cr.bottom - w->cr.top));
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnableScrollBar(HWND h, UINT bar, UINT arrows) { return W(h) != NULL; }

EXPORT BOOL WINAPI GetScrollBarInfo(HWND h, LONG id, PSCROLLBARINFO p) { return FALSE; }

/* the SCROLLBAR control */
LRESULT WINAPI scrollbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        sb_paint(w, SB_CTL);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ClientToScreen(h, &p);
        sb_track(w, SB_CTL, p.x, p.y);
        return 0;
    }
    case SBM_SETPOS: return SetScrollPos(h, SB_CTL, (int)wp, (BOOL)lp);
    case SBM_GETPOS: return GetScrollPos(h, SB_CTL);
    case SBM_SETRANGE: case SBM_SETRANGEREDRAW:
        SetScrollRange(h, SB_CTL, (int)wp, (int)lp, m == SBM_SETRANGEREDRAW);
        return 0;
    case SBM_GETRANGE: return GetScrollRange(h, SB_CTL, (int *)wp, (int *)lp);
    case SBM_SETSCROLLINFO: return SetScrollInfo(h, SB_CTL, (LPCSCROLLINFO)lp, (BOOL)wp);
    case SBM_GETSCROLLINFO: return GetScrollInfo(h, SB_CTL, (LPSCROLLINFO)lp);
    case SBM_ENABLE_ARROWS: return TRUE;
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
