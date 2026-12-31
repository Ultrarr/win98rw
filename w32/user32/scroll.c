/* USER32.DLL for win98rw: scroll bars, both the ones in a window's frame
 * (WS_VSCROLL, WS_HSCROLL) and the SCROLLBAR control. One bar is two arrow
 * buttons and a track with a thumb; clicking sends WM_VSCROLL/WM_HSCROLL
 * with SB_LINE*, SB_PAGE* or SB_THUMBTRACK/SB_THUMBPOSITION, repeating
 * while the button is held.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define SIF_RETPREV 0x1000          /* SetScrollInfo returns the position before */

/* a bar's info; the window bars' are made together, from 0 to 100, by
 * the first call that sets one (Windows 98 makes none when the window is
 * made: GetScrollInfo fails until then) */
static SCROLLINFO *info(struct wnd *w, int bar)
{
    SCROLLINFO *s = &w->sbi[bar == SB_VERT ? 1 : 0];
    if (!s->cbSize) {
        if (bar == SB_CTL) {
            s->cbSize = sizeof *s;
        } else {
            for (int i = 0; i < 2; i++) {
                w->sbi[i].cbSize = sizeof *s;
                w->sbi[i].nMax = 100;
            }
        }
    }
    return s;
}

/* ESB_DISABLE_*; a control's window that is disabled counts as both */
static int flags_of(struct wnd *w, int bar)
{
    if (bar == SB_CTL && (w->style & WS_DISABLED))
        return ESB_DISABLE_BOTH;
    return w->sbflags[bar == SB_VERT];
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
        rc_set(r, w->cr.right, w->cr.top, w->cr.right + GetSystemMetrics(SM_CXVSCROLL), w->cr.bottom);
        return 1;
    case SB_HORZ:
        if (!(w->style & WS_HSCROLL)) return 0;
        rc_set(r, w->cr.left, w->cr.bottom, w->cr.right, w->cr.bottom + GetSystemMetrics(SM_CYHSCROLL));
        return 1;
    case SB_CTL:
        *r = w->cr;
        return 1;
    }
    return 0;
}

/* along the bar's axis: arrow size, thumb start and end (absolute screen
 * coordinates, also those of a thumb that is not drawn: thumb is 0 then) */
struct geo { RECT r; int vert, a0, a1, len, arrow, t0, t1, thumb; };

static s64 range(const SCROLLINFO *s)
{
    return (s64)s->nMax - s->nMin - imax((int)s->nPage - 1, 0);
}

/* a * b / c to the nearest, halves up; c > 0 */
static int scale(s64 a, s64 b, s64 c)
{
    s64 n = 2 * a * b + c, q = n / (2 * c);
    return (int)(n < 0 && q * 2 * c != n ? q - 1 : q);
}

/* docs/cleanroom/scroll-bars.md: the arrows and the thumb of a bar without
 * a page have the sizes of the system's bars, whatever the thickness */
static void geometry(struct wnd *w, int bar, struct geo *g, int pos)
{
    SCROLLINFO *s = info(w, bar);
    g->vert = vertical(w, bar);
    g->a0 = g->vert ? g->r.top : g->r.left;
    g->a1 = g->vert ? g->r.bottom : g->r.right;
    g->len = g->a1 - g->a0;
    g->arrow = imin(GetSystemMetrics(g->vert ? SM_CYVSCROLL : SM_CXHSCROLL), g->len / 2);
    int track = g->len - 2 * g->arrow, th = GetSystemMetrics(g->vert ? SM_CYVTHUMB : SM_CXHTHUMB);
    s64 rg = range(s);
    if (s->nPage)
        th = imax(scale(track, s->nPage, (s64)s->nMax - s->nMin + 1), th / 2);
    g->t0 = g->a0 + g->arrow;
    if (rg > 0) {
        s64 p = (s64)pos - s->nMin;
        g->t0 += scale(track - th, p < 0 ? 0 : p > rg ? rg : p, rg);
    }
    g->t1 = g->t0 + th;
    g->thumb = th <= track && flags_of(w, bar) != ESB_DISABLE_BOTH;
}

/* face and highlight in turn, pixel by pixel */
void fill_dither(HDC dc, const RECT *r)
{
    enum { N = 32 };
    static HBITMAP tile;                /* two pixels bigger than N each way: a copy starts at any phase */
    static COLORREF face, light;
    static int bits;
    if (rc_empty(r))
        return;
    /* copied from a small bitmap: a fill with a pattern brush takes 40 times as long */
    COLORREF f = GetSysColor(COLOR_BTNFACE), l = GetSysColor(COLOR_BTNHIGHLIGHT);
    int depth = GetDeviceCaps(dc, BITSPIXEL);
    HDC mem = CreateCompatibleDC(dc);
    if (!tile || GetObjectType(tile) != OBJ_BITMAP || f != face || l != light || bits != depth) {
        if (tile && GetObjectType(tile) == OBJ_BITMAP)
            DeleteObject(tile);
        tile = gdi_share(CreateCompatibleBitmap(dc, N + 2, N + 2));
        SelectObject(mem, tile);
        for (int y = 0; y < 2; y++)
            for (int x = 0; x < 2; x++)
                SetPixel(mem, x, y, (x + y) & 1 ? l : f);
        for (int n = 2; n < N + 2; n *= 2) {
            BitBlt(mem, n, 0, n, n, mem, 0, 0, SRCCOPY);
            BitBlt(mem, 0, n, 2 * n, n, mem, 0, 0, SRCCOPY);
        }
        face = f, light = l, bits = depth;
    } else
        SelectObject(mem, tile);
    for (int y = r->top; y < r->bottom; y += N)
        for (int x = r->left; x < r->right; x += N)
            BitBlt(dc, x, y, imin(N, r->right - x), imin(N, r->bottom - y), mem, r->left & 1, r->top & 1, SRCCOPY);
    DeleteDC(mem);
}

/* the track on one side of the thumb; its colours are inverted while it is pressed */
static void fill_track(HDC dc, const RECT *r, int pressed)
{
    if (rc_empty(r))
        return;
    if (syscolor(COLOR_SCROLLBAR) == syscolor(COLOR_BTNHIGHLIGHT))
        FillRect(dc, r, sysbrush(COLOR_SCROLLBAR));
    else
        fill_dither(dc, r);
    if (pressed)
        InvertRect(dc, r);
}

/* an arrow button: flat while it is pressed, unlike DrawFrameControl's */
void arrow_button(HDC dc, const RECT *r, int dir, int enabled, int pressed)
{
    if (rc_empty(r))
        return;
    if (pressed) {
        RECT in = *r;
        FrameRect(dc, r, sysbrush(COLOR_BTNSHADOW));
        InflateRect(&in, -1, -1);
        FillRect(dc, &in, sysbrush(COLOR_BTNFACE));
    } else
        draw_button_face(dc, r, 0, 0);
    sb_arrow(dc, r, dir, enabled, pressed);
}

static int held = -1;               /* the part the mouse was pressed on, while its loop runs */
static int pressed_part = -1;       /* which part looks pressed: held, or -1 with the mouse elsewhere */
static struct wnd *pressed_w;
static int pressed_bar;
static int thumb_at = -1;           /* a dragged thumb: how far from the start of the bar it is, -1 not moved yet */

/* moved: only the thumb has, from t[0] to t[1] along the bar (screen
 * coordinates), and what it does not uncover is drawn already; else NULL */
static void paint_geo(struct wnd *w, int bar, HDC dc, struct geo *g, int ox, int oy, const int *moved)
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
    int f = flags_of(w, bar);
    int pp = (pressed_w == w && pressed_bar == bar) ? pressed_part : -1;
    if (moved) {
        if (g->vert)
            tr.top = imax(tr.top, moved[0] - oy), tr.bottom = imin(tr.bottom, moved[1] - oy);
        else
            tr.left = imax(tr.left, moved[0] - ox), tr.right = imin(tr.right, moved[1] - ox);
    }
    /* the thumb covers its part: not drawn twice */
    RECT part = tr;
    if (g->thumb) {
        if (g->vert) part.bottom = imin(part.bottom, th.top); else part.right = imin(part.right, th.left);
        fill_track(dc, &part, pp == SB_PAGEUP);
        part = tr;
        if (g->vert) part.top = imax(part.top, th.bottom); else part.left = imax(part.left, th.right);
    }
    fill_track(dc, &part, g->thumb && pp == SB_PAGEDOWN);
    if (!moved) {
        arrow_button(dc, &a1, g->vert ? 0 : 2, !(f & ESB_DISABLE_LTUP), pp == SB_LINEUP);
        arrow_button(dc, &a2, g->vert ? 1 : 3, !(f & ESB_DISABLE_RTDN), pp == SB_LINEDOWN);
    }
    if (!g->thumb)
        return;
    /* a thumb that only got shorter needs its new end, two lines, and not
     * the other three sides and the face again */
    if (moved && moved[0] == g->t0 && moved[1] > g->t1 && g->t1 - g->t0 >= 4 && rc_w(&th) >= 4 && rc_h(&th) >= 4) {
        RECT in = th, out = th;
        if (g->vert) {
            out.top = th.bottom - 1;
            rc_set(&in, th.left + 1, th.bottom - 2, th.right - 1, th.bottom - 1);
        } else {
            out.left = th.right - 1;
            rc_set(&in, th.right - 2, th.top + 1, th.right - 1, th.bottom - 1);
        }
        FillRect(dc, &in, sysbrush(COLOR_BTNSHADOW));
        FillRect(dc, &out, sysbrush(COLOR_3DDKSHADOW));
        return;
    }
    draw_button_face(dc, &th, 0, 0);
}

/* only: SetScrollInfo's, which draws no more of a window's bar than has
 * changed. A list box sets its bar for every item it gets. */
static void paint_bar(struct wnd *w, int bar, int only)
{
    struct geo g;
    if (!visible_chain(w) || !bar_rect(w, bar, &g.r) || rc_empty(&g.r))
        return;
    SCROLLINFO *s = info(w, bar);
    geometry(w, bar, &g, s->nPos);
    if (thumb_at >= 0 && pressed_w == w && pressed_bar == bar && g.thumb) {     /* where the mouse has it */
        int th = g.t1 - g.t0;
        g.t0 = imin(g.a0 + thumb_at, g.a1 - g.arrow - th);
        g.t1 = g.t0 + th;
    }
    int client = bar == SB_CTL, was[2], moved = 0;
    if (!client) {
        int v = bar == SB_VERT, seen = 1 + (flags_of(w, bar) & 3) + (g.thumb ? 0x80 : 0);
        short t0 = (short)(g.t0 - g.a0), t1 = (short)(g.t1 - g.a0);
        if (only && pressed_w != w && seen == w->sbseen[v]) {
            if (!g.thumb || (t0 == w->sbthumb[v][0] && t1 == w->sbthumb[v][1]))
                return;
            moved = 1;
            was[0] = g.a0 + w->sbthumb[v][0];
            was[1] = g.a0 + w->sbthumb[v][1];
        }
        w->sbseen[v] = (unsigned char)seen;
        w->sbthumb[v][0] = t0;
        w->sbthumb[v][1] = t1;
    }
    HDC dc = dc_cache_for(w, client);
    gdi_cursor(mouse_x, mouse_y, 0);
    int ox = client ? w->cr.left : w->wr.left, oy = client ? w->cr.top : w->wr.top;
    paint_geo(w, bar, dc, &g, ox, oy, moved ? was : NULL);
    DeleteDC(dc);
}
void sb_paint(struct wnd *w, int bar) { paint_bar(w, bar, 0); }

/* WM_PRINT can draw a hidden window. Leave the on-screen thumb cache alone. */
void sb_print(struct wnd *w, int bar, HDC dc)
{
    struct geo g;
    if (!bar_rect(w, bar, &g.r) || rc_empty(&g.r))
        return;
    geometry(w, bar, &g, info(w, bar)->nPos);
    paint_geo(w, bar, dc, &g, w->wr.left, w->wr.top, NULL);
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
    if (!g->thumb || g->t1 - g->t0 == g->len - 2 * g->arrow)
        return -1;                      /* no thumb, or one that cannot move */
    if (v < g->t0) return SB_PAGEUP;
    if (v >= g->t1) return SB_PAGEDOWN;
    return SB_THUMBTRACK;
}

static LONG object(int bar)
{
    return bar == SB_CTL ? OBJID_CLIENT : bar == SB_VERT ? OBJID_VSCROLL : OBJID_HSCROLL;
}

/* GetScrollBarInfo's element of a part */
static int element(int part)
{
    static const signed char of[] = { [SB_LINEUP] = 1, [SB_LINEDOWN] = 5, [SB_PAGEUP] = 2, [SB_PAGEDOWN] = 4, [SB_THUMBTRACK] = 3 };
    return part >= 0 && part <= SB_THUMBTRACK ? of[part] : 0;
}

/* The button is up: the mouse is given back, the program hears of the
 * thumb's last position, and all is drawn as it is without the mouse. */
static void let_go(struct wnd *w, int bar, int pos)
{
    HWND h = w->h;
    int part = held, sunken = pressed_part >= 0 && part != SB_THUMBTRACK;
    held = pressed_part = -1;           /* ends the loop */
    thumb_at = -1;
    if (capture_w == w)
        ReleaseCapture();
    if (W(h) == w && part == SB_THUMBTRACK)
        notify(w, bar, SB_THUMBPOSITION, pos);
    if (W(h) == w)
        sb_paint(w, bar);
    if (W(h) == w && sunken)
        ev(EVENT_OBJECT_STATECHANGE, h, object(bar), element(part));
    if (W(h) == w)
        notify(w, bar, SB_ENDSCROLL, 0);
    if (pressed_w == w)
        pressed_w = NULL;               /* until here SIF_TRACKPOS gives the last place */
    if (W(h) == w)
        ev(EVENT_SYSTEM_SCROLLINGEND, h, object(bar), 0);
}

/* WM_CANCELMODE (DefWindowProc): a drag of the window's thumb ends where it
 * began, an arrow or the track is let go */
void sb_cancel(struct wnd *w)
{
    if (pressed_w == w && held >= 0)
        let_go(w, pressed_bar, info(w, pressed_bar)->nPos);
}

/* the window goes, perhaps with its program in the middle of a drag */
PROCESS_END void sb_forget(struct wnd *w)
{
    if (pressed_w == w) {
        pressed_w = NULL;
        held = pressed_part = thumb_at = -1;
    }
}

#define HOLDS(w, h, part) (W(h) == (w) && pressed_w == (w) && held == (part))

/* The next message of the two loops below, which have the capture: 1 a
 * mouse message of the window, with the mouse at p on the screen, 0 another
 * one, dealt with, -1 the button is up without one (a program that sent the
 * press itself holds none), -2 the program ends. *due, if there is one: the
 * time to stop waiting at, 0 then. */
static int next_message(HWND h, MSG *m, POINT *p, const DWORD *due)
{
    for (;;) {
        int up = !(mouse_buttons_down() & 1);       /* asked first: its message is there by now */
        if (PeekMessageA(m, NULL, 0, 0, PM_NOREMOVE))
            break;
        if (up)
            return -1;
        if (!due)
            break;                      /* GetMessage waits */
        int left = (int)(*due - GetTickCount());
        if (left <= 0)
            return 0;
        MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)left, QS_ALLINPUT);
    }
    if (!GetMessageA(m, NULL, 0, 0)) {
        PostQuitMessage((int)m->wParam);
        return -2;
    }
    if (CallMsgFilterA(m, MSGF_SCROLLBAR) || (m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST))
        return 0;
    if (m->hwnd != h || m->message < WM_MOUSEFIRST || m->message > WM_MOUSELAST) {
        DispatchMessageA(m);
        return 0;
    }
    if (m->message > WM_MBUTTONDBLCLK)
        return 0;
    p->x = (short)LOWORD(m->lParam);
    p->y = (short)HIWORD(m->lParam);
    ClientToScreen(h, p);
    return 1;
}

/* A press on the thumb, as Windows 98 has it (docs/cleanroom/scroll-bars.md,
 * "Dragging the thumb"). The loop reads the thread's messages while the
 * window has the capture. Taken away, the drag ends without a word. */
static void thumb_track(struct wnd *w, int bar, const struct geo *at, int x, int y)
{
    HWND h = w->h;
    int start = at->t0 - at->a0, place = start, grab = (at->vert ? y : x) - start;
    int along = 2 * GetSystemMetrics(at->vert ? SM_CYVSCROLL : SM_CXHSCROLL);
    RECT reach = at->r;                 /* outside, the thumb is back at its start */
    if (at->vert)
        InflateRect(&reach, 2 * rc_w(&at->r), along);
    else
        InflateRect(&reach, along, 2 * rc_h(&at->r));
    SetCapture(h);
    if (W(h) != w || capture_w != w)
        return;
    pressed_w = w; pressed_bar = bar; held = pressed_part = SB_THUMBTRACK;
    thumb_at = -1;
    info(w, bar)->nTrackPos = info(w, bar)->nPos;
    notify(w, bar, SB_THUMBTRACK, info(w, bar)->nPos);
    if (HOLDS(w, h, SB_THUMBTRACK)) {
        SetCapture(h);                  /* again, whatever the program did */
        ev(EVENT_SYSTEM_SCROLLINGSTART, h, object(bar), 0);
    }
    while (HOLDS(w, h, SB_THUMBTRACK) && capture_w == w) {
        MSG m;
        POINT p;
        int got = next_message(h, &m, &p, NULL);
        if (!HOLDS(w, h, SB_THUMBTRACK))
            break;
        if (got < 0) {
            if (capture_w == w)
                let_go(w, bar, got == -1 ? info(w, bar)->nTrackPos : info(w, bar)->nPos);
            break;
        }
        if (!got)
            continue;
        SCROLLINFO *s = info(w, bar);
        struct geo g = *at;
        geometry(w, bar, &g, s->nPos);  /* the program may have set another range or page */
        int room = g.len - 2 * g.arrow - (g.t1 - g.t0), to = start;
        if (PtInRect(&reach, p))
            to = g.arrow + imax(imin((at->vert ? p.y : p.x) - grab - g.arrow, room), 0);
        if (to != place) {
            thumb_at = place = to;
            int pos = room > 0 && range(s) > 0 ? s->nMin + scale(to - g.arrow, range(s), room) : s->nPos;
            if (pos != s->nTrackPos) {
                s->nTrackPos = pos;
                notify(w, bar, SB_THUMBTRACK, pos);
            }
            if (HOLDS(w, h, SB_THUMBTRACK))
                sb_paint(w, bar);
        }
        if (m.message == WM_LBUTTONUP && HOLDS(w, h, SB_THUMBTRACK) && capture_w == w)
            let_go(w, bar, info(w, bar)->nTrackPos);
    }
    if (held == SB_THUMBTRACK)
        sb_forget(w);
}

/* A press on an arrow or the track (docs/cleanroom/scroll-bars.md, "Holding
 * an arrow or the track"): scrolls at once, and again each time that the
 * mouse comes back to the part or the time is over with the mouse there. */
static void part_track(struct wnd *w, int bar, int part, int x, int y)
{
    HWND h = w->h;
    POINT p = { x, y };
    UINT dbl = GetDoubleClickTime();
    DWORD wait = imax(dbl * 4 / 5, 10), due;
    SetCapture(h);
    if (W(h) != w || capture_w != w)
        return;
    pressed_w = w; pressed_bar = bar; held = pressed_part = part;
    info(w, bar)->nTrackPos = info(w, bar)->nPos;
    ev(EVENT_SYSTEM_SCROLLINGSTART, h, object(bar), 0);
    if (HOLDS(w, h, part)) {
        sb_paint(w, bar);
        ev(EVENT_OBJECT_STATECHANGE, h, object(bar), element(part));
    }
    due = GetTickCount() + wait;
    if (HOLDS(w, h, part))
        notify(w, bar, part, 0);
    while (HOLDS(w, h, part) && capture_w == w) {
        MSG m;
        struct geo g;
        int got = next_message(h, &m, &p, &due);
        if (!HOLDS(w, h, part) || capture_w != w)
            break;
        /* after the messages, like a timer's */
        int time_over = !got && (int)(due - GetTickCount()) <= 0 && !PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
        if (!HOLDS(w, h, part) || capture_w != w)
            break;
        if (got < 0) {
            let_go(w, bar, 0);
            break;
        }
        if (!got && !time_over)
            continue;
        if (!bar_rect(w, bar, &g.r))
            SetRectEmpty(&g.r);
        geometry(w, bar, &g, info(w, bar)->nPos);       /* the thumb may have come to the mouse */
        int there = part_at(&g, p.x, p.y) == part, comes = there && pressed_part < 0;
        if (there != (pressed_part >= 0)) {
            pressed_part = there ? part : -1;
            sb_paint(w, bar);
            ev(EVENT_OBJECT_STATECHANGE, h, object(bar), element(part));
        }
        if (got && m.message == WM_LBUTTONUP) {
            if (HOLDS(w, h, part))
                let_go(w, bar, 0);
        } else if (time_over || (comes && (m.message == WM_MOUSEMOVE || m.message == WM_LBUTTONDOWN))) {
            if (there)
                wait = imax(dbl / 10, 10);
            due = GetTickCount() + wait;
            if (there && HOLDS(w, h, part))
                notify(w, bar, part, 0);
        }
    }
    if (held == part && pressed_w == w) {       /* the mouse was taken away */
        sb_forget(w);
        if (W(h) == w)
            sb_paint(w, bar);
    }
}

void sb_track(struct wnd *w, int bar, int x, int y)
{
    struct geo g;
    if (!bar_rect(w, bar, &g.r) || (w->style & WS_DISABLED))
        return;
    geometry(w, bar, &g, info(w, bar)->nPos);
    int part = part_at(&g, x, y), f = flags_of(w, bar);
    if (part < 0 || (part == SB_LINEUP && (f & ESB_DISABLE_LTUP)) || (part == SB_LINEDOWN && (f & ESB_DISABLE_RTDN)))
        return;
    if (part == SB_THUMBTRACK)
        thumb_track(w, bar, &g, x, y);
    else
        part_track(w, bar, part, x, y);
}

/* ---------------------------------------------------------------- the API */

/* A SCROLLBAR control keeps its own info. The bars in a window's
 * frame are handled here without messaging a control. */

static BOOL show_bar(HWND h, int bar, BOOL show);

static int set_info(struct wnd *w, int bar, const SCROLLINFO *si, BOOL redraw)
{
    SCROLLINFO *s = info(w, bar);
    SCROLLINFO was = *s;
    int old = s->nPos, i = bar == SB_VERT;
    UINT m = si->fMask;
    int first = !w->sbmade;
    if (bar != SB_CTL)
        w->sbmade = 1;
    if (m & SIF_RANGE) { s->nMin = si->nMin; s->nMax = si->nMax; }
    if (m & SIF_PAGE) s->nPage = si->nPage;
    if (m & SIF_POS) s->nPos = si->nPos;
    s64 most = (s64)s->nMax - s->nMin + 1;
    if ((int)s->nPage > most) s->nPage = most > 0 ? (UINT)most : 0;
    s64 rg = range(s);
    if (s->nPos > s->nMin + (rg > 0 ? rg : 0)) s->nPos = s->nMin + (int)(rg > 0 ? rg : 0);
    if (s->nPos < s->nMin) s->nPos = s->nMin;
    int ret = m & SIF_RETPREV ? old : s->nPos;
    /* nothing to scroll: a window's bar goes away, or with
     * SIF_DISABLENOSCROLL its arrows are disabled; something to scroll
     * shows it again. The same range and page as before do neither: a bar
     * that ShowScrollBar hid stays hidden (Windows 98 SE) */
    int show = -1, other = first || s->nMin != was.nMin || s->nMax != was.nMax || s->nPage != was.nPage;
    if (m & (SIF_RANGE | SIF_PAGE | SIF_DISABLENOSCROLL)) {
        int f = w->sbflags[i];
        if (rg <= 0) {
            if (m & SIF_DISABLENOSCROLL)
                f = ESB_DISABLE_BOTH;
            else if (bar != SB_CTL && other && (m & (SIF_RANGE | SIF_PAGE)))
                show = 0;
        } else {
            if ((m & ~SIF_RETPREV) != SIF_PAGE)
                f = ESB_ENABLE_BOTH;
            if (bar != SB_CTL && other)
                show = 1;
        }
        w->sbflags[i] = (unsigned char)f;
        /* a control's window follows, when it is seen and redrawn */
        if (bar == SB_CTL && redraw && IsWindowVisible(w->h))
            EnableWindow(w->h, f != ESB_DISABLE_BOTH);
    }
    HWND h = w->h;
    /* news of its value whenever it is drawn again, but not where the bar
     * itself comes or goes */
    int comes = show >= 0 && !!(w->style & (i ? WS_VSCROLL : WS_HSCROLL)) != show;
    if (!comes && (redraw || bar == SB_CTL) && visible_chain(w) && (bar == SB_CTL || (w->style & (i ? WS_VSCROLL : WS_HSCROLL)))) {
        ev(EVENT_OBJECT_VALUECHANGE, h, bar == SB_CTL ? OBJID_CLIENT : i ? OBJID_VSCROLL : OBJID_HSCROLL, 0);
        if (!(w = W(h)))
            return ret;
    }
    if (comes)
        show_bar(h, bar, show);
    else if (redraw)
        paint_bar(w, bar, 1);
    return ret;
}

static BOOL get_info(struct wnd *w, int bar, LPSCROLLINFO si)
{
    if (bar != SB_CTL && !w->sbmade)
        return FALSE;
    SCROLLINFO *s = info(w, bar);
    if (si->fMask & SIF_RANGE) { si->nMin = s->nMin; si->nMax = s->nMax; }
    if (si->fMask & SIF_PAGE) si->nPage = s->nPage;
    if (si->fMask & SIF_POS) si->nPos = s->nPos;
    if (si->fMask & SIF_TRACKPOS)
        si->nTrackPos = pressed_w == w && pressed_bar == bar ? s->nTrackPos : s->nPos;
    return TRUE;
}

/* ESB_*: TRUE when the bar's state changed */
static BOOL enable_bar(struct wnd *w, int bar, UINT f)
{
    f &= ESB_DISABLE_BOTH;
    info(w, bar);
    if (bar != SB_CTL)
        w->sbmade = 1;
    int i = bar == SB_VERT;
    /* a control's window follows both arrows (its flags may have changed
     * while it was hidden, without the window) */
    int win = bar == SB_CTL && (f == ESB_ENABLE_BOTH || f == ESB_DISABLE_BOTH);
    if (w->sbflags[i] == f && (!win || !IsWindowEnabled(w->h) == (f == ESB_DISABLE_BOTH)))
        return FALSE;
    UINT was = w->sbflags[i];
    w->sbflags[i] = (unsigned char)f;
    if (win)
        EnableWindow(w->h, f == ESB_ENABLE_BOTH);
    sb_paint(w, bar);
    HWND h = w->h;
    for (UINT k = ESB_DISABLE_LTUP; k <= ESB_DISABLE_RTDN; k <<= 1)     /* its first and fifth element */
        if ((was ^ f) & k)
            ev(EVENT_OBJECT_STATECHANGE, h, bar == SB_CTL ? OBJID_CLIENT : i ? OBJID_VSCROLL : OBJID_HSCROLL,
               k == ESB_DISABLE_LTUP ? 1 : 5);
    return TRUE;
}

static BOOL bar_info(struct wnd *w, int bar, PSCROLLBARINFO p)
{
    if (!p || p->cbSize != sizeof *p)
        return FALSE;
    struct geo g;
    int shown = bar_rect(w, bar, &g.r);
    if (!shown) {                   /* where it would be */
        if (bar == SB_VERT) rc_set(&g.r, w->cr.right, w->cr.top, w->cr.right, w->cr.bottom);
        else rc_set(&g.r, w->cr.left, w->cr.bottom, w->cr.right, w->cr.bottom);
    }
    if (bar == SB_CTL && !(w->style & WS_VISIBLE))
        shown = 0;
    geometry(w, bar, &g, info(w, bar)->nPos);      /* also while the thumb is dragged */
    p->rcScrollBar = g.r;
    p->dxyLineButton = g.arrow;
    p->xyThumbTop = g.t0 - g.a0;
    p->xyThumbBottom = g.t1 - g.a0;
    p->reserved = 0;
    memset(p->rgstate, 0, sizeof p->rgstate);
    int f = flags_of(w, bar);
    /* the bar (which follows its first arrow), an arrow, the track, the
     * thumb, the track, an arrow */
    if (!shown)
        p->rgstate[0] |= STATE_SYSTEM_INVISIBLE;
    if (f & ESB_DISABLE_LTUP)
        for (int i = 0; i < 3; i++)
            p->rgstate[i] |= STATE_SYSTEM_UNAVAILABLE;
    if (f & ESB_DISABLE_RTDN)
        p->rgstate[4] |= STATE_SYSTEM_UNAVAILABLE, p->rgstate[5] |= STATE_SYSTEM_UNAVAILABLE;
    if (g.t0 == g.a0 + g.arrow)         /* no track on that side of the thumb */
        p->rgstate[2] |= STATE_SYSTEM_INVISIBLE;
    if (g.t1 == g.a1 - g.arrow)
        p->rgstate[4] |= STATE_SYSTEM_INVISIBLE;
    if (pressed_w == w && pressed_bar == bar && pressed_part >= 0)
        p->rgstate[element(pressed_part)] |= STATE_SYSTEM_PRESSED;
    return TRUE;
}

static struct wnd *bar_window(HWND h, int bar)
{
    struct wnd *w = W(h);
    if (!w || bar < SB_HORZ || bar > SB_CTL)
        return NULL;
    return w;
}

/* A window that forwarded WM_CREATE to SCROLLBAR receives flat SBM_*
 * messages. Other local procedures see the SE 16:16 alias instead. */
#define SB_SET16 (WM_USER + 9)
#define SB_GET16 (WM_USER + 10)

static LRESULT control_info(struct wnd *w, int get, BOOL redraw, LPCSCROLLINFO si)
{
    static DWORD (WINAPI *map)(const void *);
    static void (WINAPI *unmap)(DWORD);
    if (!map) {
        map = sys_proc("KERNEL32.DLL", "MapLS");
        unmap = sys_proc("KERNEL32.DLL", "UnMapLS");
    }
    redraw = redraw && visible_chain(w);
    if (w->sbctl || w->pid != ME() || !map || !unmap)
        return SendMessageA(w->h, get ? SBM_GETSCROLLINFO : SBM_SETSCROLLINFO, redraw, (LPARAM)si);
    DWORD alias = map(si);
    if (!alias)
        return 0;
    LRESULT r = SendMessageA(w->h, get ? SB_GET16 : SB_SET16, redraw, alias);
    unmap(alias);
    /* A window that ignores SB_GET16 still answers a successful query. */
    return get ? TRUE : r;
}

EXPORT int WINAPI SetScrollInfo(HWND h, int bar, LPCSCROLLINFO si, BOOL redraw)
{
    struct wnd *w = bar_window(h, bar);
    if (!w || !si)
        return 0;
    if (bar == SB_CTL)
        return (int)control_info(w, 0, redraw, si);
    return set_info(w, bar, si, redraw);
}

EXPORT BOOL WINAPI GetScrollInfo(HWND h, int bar, LPSCROLLINFO si)
{
    struct wnd *w = bar_window(h, bar);
    if (!w || !si)
        return FALSE;
    if (bar == SB_CTL)
        return (BOOL)control_info(w, 1, FALSE, si);
    return get_info(w, bar, si);
}

EXPORT int WINAPI SetScrollPos(HWND h, int bar, int pos, BOOL redraw)
{
    SCROLLINFO si = { sizeof si, SIF_POS | SIF_RETPREV, 0, 0, 0, pos, 0 };
    return SetScrollInfo(h, bar, &si, redraw);
}

EXPORT int WINAPI GetScrollPos(HWND h, int bar)
{
    struct wnd *w = bar_window(h, bar);
    if (!w)
        return 0;
    if (bar == SB_CTL)
        return (int)SendMessageA(h, SBM_GETPOS, 0, 0);
    return w->sbmade ? info(w, bar)->nPos : 0;
}

EXPORT BOOL WINAPI SetScrollRange(HWND h, int bar, int lo, int hi, BOOL redraw)
{
    struct wnd *w = bar_window(h, bar);
    if (!w)
        return FALSE;
    SCROLLINFO si = { sizeof si, SIF_RANGE, lo, hi, 0, 0, 0 };
    SetScrollInfo(h, bar, &si, redraw);
    return TRUE;
}

EXPORT BOOL WINAPI GetScrollRange(HWND h, int bar, int *lo, int *hi)
{
    struct wnd *w = bar_window(h, bar);
    if (!w || !lo || !hi)
        return FALSE;
    if (bar == SB_CTL) {
        SCROLLINFO si = { sizeof si, SIF_RANGE, 0, 0, 0, 0, 0 };
        if (!GetScrollInfo(h, bar, &si))
            return FALSE;
        *lo = si.nMin;
        *hi = si.nMax;
        return TRUE;
    }
    *lo = *hi = 0;
    if (w->sbmade) {
        *lo = info(w, bar)->nMin;
        *hi = info(w, bar)->nMax;
    }
    return TRUE;
}

static BOOL show_bar(HWND h, int bar, BOOL show)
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
        w->parts = 3;
        set_state(h, SWP_FRAMECHANGED);
    }
    return TRUE;
}

EXPORT BOOL WINAPI ShowScrollBar(HWND h, int bar, BOOL show)
{
    return show_bar(h, bar, show);
}

/* both bars of an MDI client at once, one change of its frame (mdi.c);
 * NULL: that one is not needed */
void sb_set_both(HWND h, const SCROLLINFO *horz, const SCROLLINFO *vert)
{
    struct wnd *w = W(h);
    if (!w)
        return;
    DWORD ns = (w->style & ~(WS_HSCROLL | WS_VSCROLL)) | (horz ? WS_HSCROLL : 0) | (vert ? WS_VSCROLL : 0);
    if (horz)
        *info(w, SB_HORZ) = *horz, w->sbflags[0] = 0;
    if (vert)
        *info(w, SB_VERT) = *vert, w->sbflags[1] = 0;
    w->sbmade = 1;
    if (ns != w->style) {
        w->style = ns;
        set_state(h, SWP_FRAMECHANGED);
    } else {
        if (horz) paint_bar(w, SB_HORZ, 1);
        if (vert) paint_bar(w, SB_VERT, 1);
    }
}

EXPORT BOOL WINAPI EnableScrollBar(HWND h, UINT bar, UINT arrows)
{
    struct wnd *w = W(h);
    if (!w || bar > SB_BOTH)
        return FALSE;
    if (bar == SB_CTL)
        return (BOOL)SendMessageA(h, SBM_ENABLE_ARROWS, arrows, 0);
    if (bar == SB_BOTH) {
        BOOL a = enable_bar(w, SB_HORZ, arrows);
        return enable_bar(w, SB_VERT, arrows) | a;
    }
    return enable_bar(w, (int)bar, arrows);
}

EXPORT BOOL WINAPI GetScrollBarInfo(HWND h, LONG id, PSCROLLBARINFO p)
{
    struct wnd *w = W(h);
    if (!w || !p)
        return FALSE;
    switch (id) {
    case OBJID_CLIENT:          /* a SCROLLBAR control (Windows 98 has no SBM_GETSCROLLBARINFO) */
        return GetClassLongA(h, GCL_WNDPROC) == (DWORD)(ULONG_PTR)scrollbar_proc && bar_info(w, SB_CTL, p);
    case OBJID_HSCROLL: return bar_info(w, SB_HORZ, p);
    case OBJID_VSCROLL: return bar_info(w, SB_VERT, p);
    }
    return FALSE;
}

/* the SCROLLBAR control */
LRESULT WINAPI scrollbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    switch (m) {
    case WM_CREATE:
        w->sbctl = 1;
        break;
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
    case SBM_SETPOS: {
        SCROLLINFO si = { sizeof si, SIF_POS | SIF_RETPREV, 0, 0, 0, (int)wp, 0 };
        return set_info(w, SB_CTL, &si, (BOOL)lp);
    }
    case SBM_GETPOS: return info(w, SB_CTL)->nPos;
    case SBM_SETRANGE: case SBM_SETRANGEREDRAW: {
        /* the new position if the range moved it, else 0 */
        int old = info(w, SB_CTL)->nPos;
        SCROLLINFO si = { sizeof si, SIF_RANGE, (int)wp, (int)lp, 0, 0, 0 };
        set_info(w, SB_CTL, &si, m == SBM_SETRANGEREDRAW);
        return info(w, SB_CTL)->nPos != old ? info(w, SB_CTL)->nPos : 0;
    }
    case SBM_GETRANGE:
        if (wp) *(int *)wp = info(w, SB_CTL)->nMin;
        if (lp) *(int *)lp = info(w, SB_CTL)->nMax;
        return TRUE;
    case SB_GET16: case SB_SET16: {
        static void *(WINAPI *flat)(DWORD);
        if (!flat)
            flat = sys_proc("KERNEL32.DLL", "MapSL");
        SCROLLINFO *si = flat ? flat(lp) : NULL;
        if (!si)
            return 0;
        return m == SB_GET16 ? get_info(w, SB_CTL, si) : set_info(w, SB_CTL, si, (BOOL)wp);
    }
    case SBM_SETSCROLLINFO: return lp ? set_info(w, SB_CTL, (LPCSCROLLINFO)lp, (BOOL)wp) : 0;
    case SBM_GETSCROLLINFO: return lp ? get_info(w, SB_CTL, (LPSCROLLINFO)lp) : FALSE;
    case SBM_ENABLE_ARROWS: return enable_bar(w, SB_CTL, (UINT)wp);
    case WM_ENABLE:
        w->sbflags[0] = wp ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
