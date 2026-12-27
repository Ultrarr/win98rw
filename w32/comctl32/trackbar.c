/* COMCTL32.DLL for win98rw: the trackbar (msctls_trackbar32).
 *
 * Horizontal or TBS_VERT, a channel, a thumb, tick marks (TBS_AUTOTICKS
 * every TBM_SETTICFREQ, or TBM_SETTIC), a selection range
 * (TBS_ENABLESELRANGE), buddy windows at either end and a tooltip that
 * shows the position while the thumb is dragged (TBS_TOOLTIPS). Dragging
 * the thumb sends WM_HSCROLL/WM_VSCROLL TB_THUMBTRACK, then
 * TB_THUMBPOSITION and TB_ENDTRACK; a click beside it pages; arrows,
 * Page Up/Down, Home and End move it from the keyboard.
 *
 * Behaviour that programs see:
 * - the page size follows the range (a fifth of it) until it is set;
 *   TBM_SETPAGESIZE -1 goes back to that;
 * - with TBS_AUTOTICKS the tick array is rebuilt whenever the range or the
 *   frequency changes; TBM_GETNUMTICS counts the two ends as well;
 * - the thumb is placed when the control gets its size, when the user moves
 *   it and by a change asked for with redraw; after any other change it is
 *   drawn, and TBM_GETTHUMBRECT tells it, where it was;
 * - without TBS_FIXEDLENGTH the thumb follows the size of the control and
 *   TBM_SETTHUMBLENGTH does nothing;
 * - a change asked for with redraw is drawn at once; every drawing asks
 *   the parent for WM_CTLCOLORSTATIC and sends NM_CUSTOMDRAW.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct tk {
    int min, max, pos, page, line, freq;
    int selmin, selmax, selected;       /* selected: one was asked for, and not taken away */
    int *tics, ntics, captics;
    int drag, drag_off;
    int thumblen;
    int thick;                  /* its size along the channel when it had to be made smaller, or 0 */
    RECT th;                    /* the thumb as last placed */
    HWND buddy[2];              /* [0] left/top, [1] right/bottom */
    HWND tip;
    int tipside;
    BOOL unicode;
};

static int vert(HWND h) { return (cc_style(h) & TBS_VERT) != 0; }
static int page_of(struct tk *t) { return t->page == -1 ? (t->max - t->min) / 5 : t->page; }

/* the selection range only exists with TBS_ENABLESELRANGE */
static int has_sel(HWND h) { return (cc_style(h) & TBS_ENABLESELRANGE) != 0; }

/* How long the thumb is in a control of this size. The 4 that leaves room for
 * the tick marks is the least there is. */
static void fit_thumb(HWND h, struct tk *t)
{
    static const signed char tight[] = { 5, 6, 6, 7, 9, 10, 10, 11, 12, 13 };   /* 13 to 22 high */
    if (cc_style(h) & TBS_FIXEDLENGTH)
        return;
    RECT c;
    GetClientRect(h, &c);
    int across = vert(h) ? c.right : c.bottom;
    t->thick = !has_sel(h) || across > 22 ? 0 : across < 17 ? 3 : across < 22 ? 5 : 7;
    if (has_sel(h))
        t->thumblen = across > 22 ? 23 : across < 13 ? 4 : tight[across - 13];
    else
        t->thumblen = across > 20 ? 21 : imax(4, across - 6);
}

/* its size along the channel, always odd */
static int thick(HWND h, struct tk *t) { return t->thick ? t->thick : (has_sel(h) ? t->thumblen * 9 / 40 : t->thumblen / 4) * 2 + 1; }

/* where the thumb begins across the channel: tick marks go before it */
static int thumb_top(HWND h)
{
    DWORD st = cc_style(h);
    return !(st & TBS_NOTICKS) && (st & (TBS_BOTH | TBS_TOP)) ? 10 : 2;
}

/* the client pixels between the middle of the thumb at the least and at the
 * greatest position */
static void span(HWND h, struct tk *t, int *a, int *b)
{
    RECT c;
    GetClientRect(h, &c);
    int len = vert(h) ? c.bottom : c.right, w = thick(h, t), edge = w / 2 + 3;
    *a = edge + w / 2;
    *b = imax(*a + 1, len - edge - w + w / 2);
}

static int to_px(HWND h, struct tk *t, int v)
{
    int a, b;
    span(h, t, &a, &b);
    if (t->max <= t->min)
        return a;
    v = imax(t->min, imin(t->max, v));
    int all = t->max - t->min;
    return a + (int)(((long long)(v - t->min) * (b - a) + all / 2) / all);
}

static int from_px(HWND h, struct tk *t, int px)
{
    int a, b;
    span(h, t, &a, &b);
    if (b <= a || t->max <= t->min)
        return t->min;
    int v = t->min + (int)(((long long)(px - a) * (t->max - t->min) + (b - a) / 2) / (b - a));
    return imax(t->min, imin(t->max, v));
}

static void place_thumb(HWND h, struct tk *t)
{
    int w = thick(h, t), at = to_px(h, t, t->pos) - w / 2, top = thumb_top(h);
    if (vert(h))
        SetRect(&t->th, top, at, top + t->thumblen, at + w);
    else
        SetRect(&t->th, at, top, at + w, top + t->thumblen);
}

/* The channel lies across the middle of the thumb, away from its point; with
 * a selection range it is three quarters as wide as the thumb is long. A
 * vertical one is told, as on Windows 98, with x and y exchanged. */
static void channel_rect(HWND h, struct tk *t, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    DWORD st = cc_style(h);
    int len = vert(h) ? c.bottom : c.right, wide = has_sel(h) ? t->thumblen / 4 * 3 : 4, edge = thick(h, t) / 2 + 3;
    int top = thumb_top(h) + (t->thumblen - wide) / 2 + (st & TBS_BOTH ? 0 : st & TBS_TOP ? 1 : -1);
    SetRect(r, edge, top, len - edge, top + wide);
}

static void exchange(RECT *r) { SetRect(r, r->top, r->left, r->bottom, r->right); }

/* ------------------------------------------------------------- tics */

static void add_tic(struct tk *t, int v)
{
    int *all = cc_grow(t->tics, &t->captics, t->ntics, t->ntics + 1, sizeof *all);
    if (!all)
        return;
    t->tics = all;
    t->tics[t->ntics++] = v;
}

/* TBS_AUTOTICKS: a tick every freq units strictly inside the range. */
static void auto_tics(HWND h, struct tk *t)
{
    if (!(cc_style(h) & TBS_AUTOTICKS))
        return;
    t->ntics = 0;
    if (t->freq <= 0)
        return;
    for (long long v = (long long)t->min + t->freq; v < t->max; v += t->freq)
        add_tic(t, (int)v);
}

static int tic_px(HWND h, struct tk *t, int v) { return to_px(h, t, v); }

/* ------------------------------------------------------------ drawing */

static LRESULT custom(HWND h, HDC dc, DWORD stage, DWORD_PTR item, RECT *r)
{
    NMCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.dwDrawStage = stage;
    cd.hdc = dc;
    if (r)
        cd.rc = *r;
    cd.dwItemSpec = item;
    if (GetFocus() == h)
        cd.uItemState = CDIS_FOCUS;
    return cc_notify(h, NM_CUSTOMDRAW, &cd.hdr);
}

/* one mark: along the channel at p, across it from a to b (not b itself) */
static void mark(HDC dc, int v, int p, int a, int b)
{
    MoveToEx(dc, v ? a : p, v ? p : a, NULL);
    LineTo(dc, v ? b : p, v ? p : b);
}

/* The ends are marked by 4 pixels, the ticks by 3, one pixel away from the
 * thumb; the selection by a triangle outside of each of its ends. */
static void draw_tics(HWND h, struct tk *t, HDC dc)
{
    DWORD st = cc_style(h);
    HGDIOBJ op = SelectObject(dc, GetStockObject(BLACK_PEN));
    COLORREF ink = GetSysColor(COLOR_BTNTEXT);
    HPEN pen = ink ? CreatePen(PS_SOLID, 1, ink) : NULL;
    if (pen)
        SelectObject(dc, pen);
    int v = vert(h), top = thumb_top(h), marks = has_sel(h) && t->selected;
    for (int below = 0; below < 2; below++) {
        if (!(st & TBS_BOTH) && below == ((st & TBS_TOP) != 0))
            continue;
        int by = below ? 1 : -1, y = below ? top + t->thumblen + 1 : top - 2;
        for (int k = -2; k < t->ntics; k++) {
            int at = k == -2 ? t->min : k == -1 ? t->max : t->tics[k];
            mark(dc, v, to_px(h, t, at), y, y + by * (k < 0 ? 4 : 3));
        }
        for (int k = 0; marks && k < 3; k++) {
            mark(dc, v, to_px(h, t, t->selmin) - k, y + by * k, y + by * 3);
            mark(dc, v, to_px(h, t, t->selmax) + k, y + by * k, y + by * 3);
        }
    }
    SelectObject(dc, op);
    if (pen)
        DeleteObject(pen);
}

/* a line through the points, the last one drawn too */
static void path(HDC dc, int colour, int x, int y, int n, const POINT *p)
{
    POINT q[5];
    HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(colour));
    HGDIOBJ old = SelectObject(dc, pen);
    for (int i = 0; i < n; i++)
        q[i].x = x + p[i].x, q[i].y = y + p[i].y;
    q[n].x = q[n - 1].x + 1;
    q[n].y = q[n - 1].y;
    Polyline(dc, q, n + 1);
    SelectObject(dc, old);
    DeleteObject(pen);
}
#define PATH(c, ...) do { const POINT p_[] = { __VA_ARGS__ }; path(dc, c, x, y, sizeof p_ / sizeof *p_, p_); } while (0)

/* The thumb points at the tick marks, or is a rectangle between them on both
 * sides; its face is dithered while it is dragged or the control is off. */
static void draw_thumb(HWND h, struct tk *t, HDC dc)
{
    static const WORD chess[8] = { 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA };
    enum { DOWN, UP, RIGHT, LEFT, BLOCK };
    DWORD st = cc_style(h);
    int x = t->th.left, y = t->th.top, w = t->th.right - x, ht = t->th.bottom - y;
    int across = vert(h) ? ht : w, q = across / 2;
    int shape = st & TBS_BOTH || q < 1 ? BLOCK : vert(h) ? (st & TBS_LEFT ? LEFT : RIGHT) : st & TBS_TOP ? UP : DOWN;
    int body = (vert(h) ? w : ht) - (shape == BLOCK ? 0 : q);
    HBITMAP bm = t->drag || !IsWindowEnabled(h) ? CreateBitmap(8, 8, 1, 1, chess) : NULL;
    HBRUSH face = bm ? CreatePatternBrush(bm) : GetSysColorBrush(COLOR_3DFACE);
    COLORREF ink = SetTextColor(dc, GetSysColor(COLOR_3DFACE)), back = SetBkColor(dc, GetSysColor(COLOR_3DHILIGHT));
    RECT r = t->th;
    switch (shape) {
    case DOWN: r.bottom = y + body; break;
    case UP: r.top = y + q; break;
    case RIGHT: r.right = x + body; break;
    case LEFT: r.left = x + q; break;
    }
    FillRect(dc, &r, face);
    for (int k = 1; shape != BLOCK && k <= q; k++) {     /* each step towards the point */
        RECT s = r;
        if (vert(h)) {
            s.top += k, s.bottom -= k;
            s.left = shape == RIGHT ? r.right + k - 1 : x + q - k;
            s.right = s.left + 1;
        } else {
            s.left += k, s.right -= k;
            s.top = shape == DOWN ? r.bottom + k - 1 : y + q - k;
            s.bottom = s.top + 1;
        }
        FillRect(dc, &s, face);
    }
    SetTextColor(dc, ink);
    SetBkColor(dc, back);
    if (bm) {
        DeleteObject(face);
        DeleteObject(bm);
    }
    /* shadow, light, highlight, dark shadow: the later one wins a corner */
    switch (shape) {
    case DOWN:
        PATH(COLOR_3DSHADOW, { w - 2, 1 }, { w - 2, body - 1 }, { q, ht - 2 });
        PATH(COLOR_3DLIGHT, { imax(1, w - 3), 1 }, { 1, 1 }, { 1, imin(body - 1, ht - 3) }, { imax(1, q - 1), ht - 3 });
        PATH(COLOR_3DHILIGHT, { w - 2, 0 }, { 0, 0 }, { 0, body - 1 }, { q - 1, ht - 2 });
        PATH(COLOR_3DDKSHADOW, { w - 1, 0 }, { w - 1, body - 1 }, { q, ht - 1 });
        break;
    case UP:
        PATH(COLOR_3DSHADOW, { 1, ht - 2 }, { w - 2, ht - 2 }, { w - 2, q }, { q, 1 });
        if (ht > 4)
            PATH(COLOR_3DLIGHT, { 1, ht - 3 }, { 1, imax(2, q) }, { imax(1, q - 1), 2 });
        PATH(COLOR_3DHILIGHT, { 0, ht - 2 }, { 0, q }, { q - 1, 1 });
        PATH(COLOR_3DDKSHADOW, { 0, ht - 1 }, { w - 1, ht - 1 }, { w - 1, q }, { q, 0 });
        break;
    case RIGHT:                 /* the upper side of the point is lit twice, the light outside */
        PATH(COLOR_3DSHADOW, { 1, ht - 2 }, { body - 1, ht - 2 }, { w - 2, q });
        if (q > 1)
            PATH(COLOR_3DLIGHT, { 1, ht - 3 }, { 1, 1 }, { body - 1, 1 });
        else if (w > 4)
            PATH(COLOR_3DLIGHT, { 2, 1 }, { w - 3, 1 });
        PATH(COLOR_3DLIGHT, { body, 0 }, { w - 1, q - 1 });
        PATH(COLOR_3DHILIGHT, { 0, ht - 2 }, { 0, 0 }, { body - 1, 0 }, { w - 2, q - 1 });
        PATH(COLOR_3DDKSHADOW, { 0, ht - 1 }, { body - 1, ht - 1 }, { w - 1, q });
        break;
    case LEFT:
        PATH(COLOR_3DSHADOW, { w - 2, 1 }, { w - 2, ht - 2 }, { q, ht - 2 }, { 1, q });
        if (q > 1)
            PATH(COLOR_3DLIGHT, { w - 3, 1 }, { q, 1 }, { 2, q - 1 });
        else if (w > 4)
            PATH(COLOR_3DLIGHT, { 2, 1 }, { w - 3, 1 });
        PATH(COLOR_3DHILIGHT, { w - 2, 0 }, { q, 0 }, { 1, q - 1 });
        PATH(COLOR_3DDKSHADOW, { w - 1, 0 }, { w - 1, ht - 1 }, { q, ht - 1 }, { 0, q });
        break;
    default:
        PATH(COLOR_3DSHADOW, { 1, ht - 2 }, { w - 2, ht - 2 }, { w - 2, 1 });
        PATH(COLOR_3DLIGHT, { 1, ht - 3 }, { 1, 1 }, { imax(1, w - 3), 1 });
        PATH(COLOR_3DHILIGHT, { 0, ht - 2 }, { 0, 0 }, { imax(0, w - 2), 0 });
        PATH(COLOR_3DDKSHADOW, { 0, ht - 1 }, { w - 1, ht - 1 }, { w - 1, 0 });
    }
}

static void paint(HWND h, struct tk *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HBRUSH bg = (HBRUSH)SendMessageA(cc_parent(h), WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h);
    LRESULT cdr = custom(h, dc, CDDS_PREPAINT, 0, &c);
    if (cdr & CDRF_SKIPDEFAULT)
        goto done;
    FillRect(dc, &c, bg ? bg : GetSysColorBrush(COLOR_3DFACE));
    DWORD st = cc_style(h);
    int items = (cdr & CDRF_NOTIFYITEMDRAW) != 0;
    RECT ch;
    channel_rect(h, t, &ch);
    if (vert(h))
        exchange(&ch);
    if (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_CHANNEL, &ch) & CDRF_SKIPDEFAULT)) {
        RECT s = ch;
        DrawEdge(dc, &s, EDGE_SUNKEN, BF_RECT | BF_ADJUST);
        if (st & TBS_ENABLESELRANGE) {
            FillRect(dc, &s, GetSysColorBrush(COLOR_3DHILIGHT));
            InflateRect(&s, -1, -1);
            if (vert(h)) { s.top = to_px(h, t, t->selmin) + 1; s.bottom = to_px(h, t, t->selmax); }
            else { s.left = to_px(h, t, t->selmin) + 1; s.right = to_px(h, t, t->selmax); }
            if (t->selected && t->selmax > t->selmin)      /* over all of a channel too thin for it */
                FillRect(dc, &s, GetSysColorBrush(COLOR_HIGHLIGHT));
        }
        if (items)
            custom(h, dc, CDDS_ITEMPOSTPAINT, TBCD_CHANNEL, &ch);
    }
    if (!(st & TBS_NOTICKS) && (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_TICS, &c) & CDRF_SKIPDEFAULT))) {
        draw_tics(h, t, dc);
        if (items)
            custom(h, dc, CDDS_ITEMPOSTPAINT, TBCD_TICS, &c);
    }
    if (!(st & TBS_NOTHUMB) && (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_THUMB, &t->th) & CDRF_SKIPDEFAULT))) {
        draw_thumb(h, t, dc);
        if (items)
            custom(h, dc, CDDS_ITEMPOSTPAINT, TBCD_THUMB, &t->th);
    }
    if (GetFocus() == h) {
        RECT f = c;
        COLORREF fg = SetTextColor(dc, 0), bk = SetBkColor(dc, RGB(255, 255, 255));
        DrawFocusRect(dc, &f);
        SetTextColor(dc, fg);
        SetBkColor(dc, bk);
    }
    if (cdr & CDRF_NOTIFYPOSTPAINT)
        custom(h, dc, CDDS_POSTPAINT, 0, &c);
done:
    if (!given)
        EndPaint(h, &ps);
}

/* A change asked for with redraw is drawn before the message returns. */
static void redraw(HWND h, struct tk *t)
{
    place_thumb(h, t);
    InvalidateRect(h, NULL, FALSE);
    UpdateWindow(h);
}

/* ------------------------------------------------------------ buddies */

static void align_buddies(HWND h, struct tk *t)
{
    HWND p = GetParent(h);
    RECT me;
    GetWindowRect(h, &me);
    if (p)
        MapWindowPoints(NULL, p, (POINT *)&me, 2);
    for (int i = 0; i < 2; i++) {
        HWND b = t->buddy[i];
        if (!b || !IsWindow(b) || GetParent(b) != p)
            continue;
        RECT r;
        GetWindowRect(b, &r);
        int w = r.right - r.left, ht = r.bottom - r.top, x, y;
        if (vert(h)) {
            x = (me.left + me.right) / 2 - w / 2;
            y = i == 0 ? me.top - ht : me.bottom;
        } else {
            x = i == 0 ? me.left - w : me.right;
            y = (me.top + me.bottom) / 2 - ht / 2;
        }
        SetWindowPos(b, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

/* ------------------------------------------------------------ tooltip */

static void tip_show(HWND h, struct tk *t, int on)
{
    if (!t->tip || !(cc_style(h) & TBS_TOOLTIPS))
        return;
    TOOLINFOA ti;
    char s[16];
    snprintf_(s, sizeof s, "%d", t->pos);
    cc_tool(&ti, h, TTF_TRACK | TTF_ABSOLUTE, s);
    if (!on) {
        SendMessageA(t->tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
        return;
    }
    SendMessageA(t->tip, TTM_UPDATETIPTEXTA, 0, (LPARAM)&ti);
    POINT p;
    switch (t->tipside) {
    case TBTS_LEFT: p.x = t->th.left - 4; p.y = t->th.top; break;
    case TBTS_RIGHT: p.x = t->th.right + 4; p.y = t->th.top; break;
    case TBTS_BOTTOM: p.x = t->th.left; p.y = t->th.bottom + 4; break;
    default: p.x = t->th.left; p.y = t->th.top - 22; break;
    }
    ClientToScreen(h, &p);
    SendMessageA(t->tip, TTM_TRACKPOSITION, 0, MAKELPARAM(p.x, p.y));
    SendMessageA(t->tip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&ti);
}

static void make_tip(HWND h, struct tk *t)  /* nobody is told, unlike with the other controls */
{
    t->tip = cc_make_tip(h, WS_EX_TOPMOST, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, TTF_TRACK | TTF_ABSOLUTE, "");
}

/* ------------------------------------------------------- moving thumb */

static void notify(HWND h, int code, int pos)
{
    SendMessageA(cc_parent(h), vert(h) ? WM_VSCROLL : WM_HSCROLL, MAKEWPARAM(code, pos), (LPARAM)h);
}

/* the user moved the thumb */
static void user_pos(HWND h, struct tk *t, int v, int code)
{
    v = imax(t->min, imin(t->max, v));
    if (v != t->pos) {
        t->pos = v;
        redraw(h, t);
        if (DATA(h) != t)
            return;
        if (t->drag)
            tip_show(h, t, 1);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        if (DATA(h) != t)
            return;
    }
    if (code >= 0)
        notify(h, code, (code == TB_THUMBTRACK || code == TB_THUMBPOSITION) ? v : 0);
}

/* After the range changed the position is pulled back inside it (the
 * maximum first, so a range turned upside down leaves it at the minimum). */
static void range_changed(HWND h, struct tk *t, WPARAM redraw_now)
{
    if (t->pos > t->max)
        t->pos = t->max;
    if (t->pos < t->min)
        t->pos = t->min;
    if (t->selected) {
        t->selmin = imax(t->min, t->selmin);
        t->selmax = imin(t->max, t->selmax);
    }
    auto_tics(h, t);
    if (redraw_now)
        redraw(h, t);
}

LRESULT WINAPI trackbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tk *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        SET_DATA(h, t);
        t->max = 100;
        t->page = -1;
        t->line = 1;
        t->freq = 1;
        t->thumblen = 21;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        t->unicode = cc_created(h, cc_parent(h));
        fit_thumb(h, t);
        place_thumb(h, t);
        if (cc_style(h) & TBS_TOOLTIPS)
            make_tip(h, t);
        return 0;
    case WM_DESTROY:
        if (t->tip && IsWindow(t->tip))
            DestroyWindow(t->tip);
        t->tip = NULL;
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        mem_free(t->tics);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_PAINT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        fit_thumb(h, t);
        redraw(h, t);
        if (DATA(h) != t)
            return 0;
        align_buddies(h, t);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ENABLE: case WM_SYSCOLORCHANGE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        POINT p = { GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp) };
        RECT th = t->th;
        InflateRect(&th, 2, 2);
        int at = vert(h) ? p.y : p.x;
        if (PtInRect(&th, p)) {
            t->drag = 1;
            place_thumb(h, t);
            t->drag_off = at - to_px(h, t, t->pos);
            InvalidateRect(h, NULL, FALSE);
            SetCapture(h);
            tip_show(h, t, 1);
            notify(h, TB_THUMBTRACK, t->pos);
        } else {
            int cur = to_px(h, t, t->pos), pg = page_of(t);
            user_pos(h, t, t->pos + (at < cur ? -pg : pg), at < cur ? TB_PAGEUP : TB_PAGEDOWN);
            notify(h, TB_ENDTRACK, 0);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (t->drag) {
            int at = vert(h) ? GET_Y_LPARAM_(lp) : GET_X_LPARAM_(lp);
            user_pos(h, t, from_px(h, t, at - t->drag_off), TB_THUMBTRACK);
        }
        return 0;
    case WM_LBUTTONUP:
        if (t->drag) {
            t->drag = 0;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            tip_show(h, t, 0);
            notify(h, TB_THUMBPOSITION, t->pos);
            notify(h, TB_ENDTRACK, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (t->drag && (HWND)lp != h) {
            t->drag = 0;
            InvalidateRect(h, NULL, FALSE);
            tip_show(h, t, 0);
        }
        return 0;
    case WM_KEYDOWN: {
        int code = -1, v = t->pos;
        switch (wp) {
        case VK_LEFT: case VK_UP: v -= t->line; code = TB_LINEUP; break;
        case VK_RIGHT: case VK_DOWN: v += t->line; code = TB_LINEDOWN; break;
        case VK_PRIOR: v -= page_of(t); code = TB_PAGEUP; break;
        case VK_NEXT: v += page_of(t); code = TB_PAGEDOWN; break;
        case VK_HOME: v = t->min; code = TB_TOP; break;
        case VK_END: v = t->max; code = TB_BOTTOM; break;
        default: return DefWindowProcA(h, m, wp, lp);
        }
        user_pos(h, t, v, code);
        cc_key_used(h);
        return 0;
    }
    case WM_KEYUP:
        if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN || wp == VK_PRIOR || wp == VK_NEXT ||
            wp == VK_HOME || wp == VK_END)
            notify(h, TB_ENDTRACK, 0);
        return 0;

    case TBM_GETPOS: return t->pos;
    case TBM_GETRANGEMIN: return t->min;
    case TBM_GETRANGEMAX: return t->max;
    case TBM_SETPOS: {
        int v = imax(t->min, imin(t->max, (int)lp)), moved = v != t->pos;
        if (moved) {
            t->pos = v;
            if (wp) {
                place_thumb(h, t);
                InvalidateRect(h, NULL, FALSE);
            }
        }
        if (wp)
            UpdateWindow(h);
        if (wp && moved)            /* as on Windows 98 nobody hears of one that is not drawn */
            cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        return 0;
    }
    case TBM_SETRANGE:
        t->min = (short)LOWORD(lp);
        t->max = (short)HIWORD(lp);
        range_changed(h, t, wp);
        return 0;
    case TBM_SETRANGEMIN:
        t->min = (int)lp;
        range_changed(h, t, wp);
        return 0;
    case TBM_SETRANGEMAX:
        t->max = (int)lp;
        range_changed(h, t, wp);
        return 0;
    case TBM_SETTICFREQ:
        t->freq = (int)wp;
        t->ntics = 0;
        auto_tics(h, t);
        redraw(h, t);
        return 0;
    case TBM_SETTIC:
        if ((int)lp < t->min || (int)lp > t->max)
            return FALSE;
        add_tic(t, (int)lp);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case TBM_CLEARTICS:
        t->ntics = 0;
        if (wp)
            redraw(h, t);
        return 0;
    case TBM_GETNUMTICS:
        return (cc_style(h) & TBS_NOTICKS) ? 0 : t->ntics + 2;
    case TBM_GETPTICS:
        return (LRESULT)t->tics;
    case TBM_GETTIC:
        return (int)wp >= 0 && (int)wp < t->ntics ? t->tics[wp] : -1;
    case TBM_GETTICPOS:
        return (int)wp >= 0 && (int)wp < t->ntics ? tic_px(h, t, t->tics[wp]) : -1;
    case TBM_SETPAGESIZE: { int o = page_of(t); t->page = (int)lp; return o; }
    case TBM_GETPAGESIZE: return page_of(t);
    case TBM_SETLINESIZE: return cc_swap(t->line, (int)lp);
    case TBM_GETLINESIZE: return t->line;
    /* The start is kept at or above the minimum, the end at or below the
     * maximum; the one that was not set follows the other. */
    case TBM_SETSEL:
        if (!has_sel(h))
            return 0;
        t->selmin = imax(t->min, (short)LOWORD(lp));
        t->selmax = imax(t->selmin, imin(t->max, (short)HIWORD(lp)));
        t->selected = 1;
        if (wp) redraw(h, t);
        return 0;
    case TBM_SETSELSTART: case TBM_SETSELEND:
        if (!has_sel(h))
            return 0;
        if (m == TBM_SETSELSTART) {
            t->selmin = imax(t->min, (int)lp);
            t->selmax = imax(t->selmin, t->selmax);
        } else {
            t->selmax = imin(t->max, (int)lp);
            t->selmin = imin(t->selmin, t->selmax);
        }
        t->selected = 1;
        if (wp) redraw(h, t);
        return 0;
    case TBM_GETSELSTART: return t->selmin;
    case TBM_GETSELEND: return t->selmax;
    case TBM_CLEARSEL:
        t->selmin = t->selmax = -1;
        t->selected = 0;
        if (wp) redraw(h, t);
        return 0;
    case TBM_GETTHUMBRECT:
        if (lp) *(RECT *)lp = t->th;
        return 0;
    case TBM_GETCHANNELRECT:
        if (lp) {
            channel_rect(h, t, (RECT *)lp);
        }
        return 0;
    case TBM_SETTHUMBLENGTH:
        if (cc_style(h) & TBS_FIXEDLENGTH) {
            t->thumblen = imax(4, (int)wp);
            redraw(h, t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case TBM_GETTHUMBLENGTH:
        return t->thumblen;
    case TBM_SETBUDDY: {
        int i = wp ? 0 : 1;
        HWND o = t->buddy[i];
        t->buddy[i] = (HWND)lp;
        align_buddies(h, t);
        redraw(h, t);
        InvalidateRect(h, NULL, FALSE);
        return (LRESULT)o;
    }
    case TBM_GETBUDDY:
        return (LRESULT)t->buddy[wp ? 0 : 1];
    case TBM_SETTOOLTIPS:
        t->tip = (HWND)wp;
        return 0;
    case TBM_GETTOOLTIPS:
        return (LRESULT)t->tip;
    case TBM_SETTIPSIDE: return cc_swap(t->tipside, (int)wp);
    case TBM_SETUNICODEFORMAT: return cc_swap(t->unicode, wp != 0);
    case TBM_GETUNICODEFORMAT:
        return t->unicode;
    }
    return DefWindowProcA(h, m, wp, lp);
}
