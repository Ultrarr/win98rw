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
 * - the thumb rectangle is computed when the control is drawn or the
 *   position is set with redraw, not on every change, so TBM_GETTHUMBRECT
 *   tells where the thumb is on screen;
 * - a change asked for with redraw is drawn at once; every drawing asks
 *   the parent for WM_CTLCOLORSTATIC and sends NM_CUSTOMDRAW.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct tk {
    int min, max, pos, page, line, freq;
    int selmin, selmax;
    int *tics, ntics, captics;
    int drag, drag_off;
    int thumblen;
    RECT th;                    /* the thumb as last placed */
    HWND buddy[2];              /* [0] left/top, [1] right/bottom */
    HWND tip;
    int tipside;
    BOOL unicode;
};

#define TH 10           /* thumb thickness along the channel */

static int vert(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & TBS_VERT) != 0; }
static int style(HWND h) { return (int)GetWindowLongA(h, GWL_STYLE); }

static int page_of(struct tk *t) { return t->page == -1 ? (t->max - t->min) / 5 : t->page; }

/* the channel's usable span in client pixels */
static void span(HWND h, int *a, int *b)
{
    RECT c;
    GetClientRect(h, &c);
    int len = vert(h) ? c.bottom : c.right;
    *a = TH / 2 + 4;
    *b = imax(*a + 1, len - TH / 2 - 4);
}

static int to_px(HWND h, struct tk *t, int v)
{
    int a, b;
    span(h, &a, &b);
    if (t->max <= t->min)
        return a;
    v = imax(t->min, imin(t->max, v));
    return a + (int)((long long)(v - t->min) * (b - a) / (t->max - t->min));
}

static int from_px(HWND h, struct tk *t, int px)
{
    int a, b;
    span(h, &a, &b);
    if (b <= a || t->max <= t->min)
        return t->min;
    int v = t->min + (int)(((long long)(px - a) * (t->max - t->min) + (b - a) / 2) / (b - a));
    return imax(t->min, imin(t->max, v));
}

static void place_thumb(HWND h, struct tk *t)
{
    RECT c;
    GetClientRect(h, &c);
    int p = to_px(h, t, t->pos), half = t->thumblen / 2;
    if (vert(h))
        SetRect(&t->th, c.right / 2 - half, p - TH / 2, c.right / 2 - half + t->thumblen, p + TH / 2);
    else
        SetRect(&t->th, p - TH / 2, c.bottom / 2 - half, p + TH / 2, c.bottom / 2 - half + t->thumblen);
}

static void channel_rect(HWND h, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    int a, b;
    span(h, &a, &b);
    if (vert(h))
        SetRect(r, c.right / 2 - 2, a - 2, c.right / 2 + 2, b + 2);
    else
        SetRect(r, a - 2, c.bottom / 2 - 2, b + 2, c.bottom / 2 + 2);
}

/* ------------------------------------------------------------- tics */

static void add_tic(struct tk *t, int v)
{
    if (t->ntics == t->captics) {
        int cap = t->captics ? t->captics * 2 : 16;
        int *n = mem_alloc((unsigned)cap * sizeof *n);
        if (!n)
            return;
        if (t->tics) {
            memcpy(n, t->tics, (unsigned)t->ntics * sizeof *n);
            mem_free(t->tics);
        }
        t->tics = n;
        t->captics = cap;
    }
    t->tics[t->ntics++] = v;
}

/* TBS_AUTOTICKS: a tick every freq units strictly inside the range. */
static void auto_tics(HWND h, struct tk *t)
{
    if (!(style(h) & TBS_AUTOTICKS))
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

static void draw_tics(HWND h, struct tk *t, HDC dc, RECT *c)
{
    DWORD st = style(h);
    HGDIOBJ op = SelectObject(dc, GetStockObject(BLACK_PEN));
    int both = (st & TBS_BOTH) != 0, other = (st & TBS_TOP) != 0;   /* TBS_TOP == TBS_LEFT */
    int half = t->thumblen / 2;
    for (int pass = 0; pass < 2; pass++) {
        int side = pass == 0 ? (other ? 0 : 1) : (other ? 1 : 0);
        if (pass == 1 && !both)
            break;
        for (int k = -2; k < t->ntics; k++) {
            int v = k == -2 ? t->min : k == -1 ? t->max : t->tics[k];
            int p = tic_px(h, t, v), len = k < 0 ? 4 : 3;
            if (vert(h)) {
                int x = side ? c->right / 2 + half + 2 : c->right / 2 - half - 2 - len;
                MoveToEx(dc, x, p, NULL);
                LineTo(dc, x + len, p);
            } else {
                int y = side ? c->bottom / 2 + half + 2 : c->bottom / 2 - half - 2 - len;
                MoveToEx(dc, p, y, NULL);
                LineTo(dc, p, y + len);
            }
        }
    }
    SelectObject(dc, op);
}

static void paint(HWND h, struct tk *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    place_thumb(h, t);
    HBRUSH bg = (HBRUSH)SendMessageA(cc_parent(h), WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h);
    LRESULT cdr = custom(h, dc, CDDS_PREPAINT, 0, &c);
    if (cdr & CDRF_SKIPDEFAULT)
        goto done;
    FillRect(dc, &c, bg ? bg : GetSysColorBrush(COLOR_3DFACE));
    DWORD st = style(h);
    int items = (cdr & CDRF_NOTIFYITEMDRAW) != 0;
    RECT ch;
    channel_rect(h, &ch);
    if (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_CHANNEL, &ch) & CDRF_SKIPDEFAULT)) {
        DrawEdge(dc, &ch, EDGE_SUNKEN, BF_RECT);
        if ((st & TBS_ENABLESELRANGE) && t->selmax > t->selmin) {
            RECT s = ch;
            InflateRect(&s, -2, -2);
            if (vert(h)) { s.top = to_px(h, t, t->selmin); s.bottom = to_px(h, t, t->selmax); }
            else { s.left = to_px(h, t, t->selmin); s.right = to_px(h, t, t->selmax); }
            FillRect(dc, &s, GetSysColorBrush(COLOR_HIGHLIGHT));
        }
        if (items)
            custom(h, dc, CDDS_ITEMPOSTPAINT, TBCD_CHANNEL, &ch);
    }
    if (!(st & TBS_NOTICKS) && (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_TICS, &c) & CDRF_SKIPDEFAULT))) {
        draw_tics(h, t, dc, &c);
        if (items)
            custom(h, dc, CDDS_ITEMPOSTPAINT, TBCD_TICS, &c);
    }
    if (!(st & TBS_NOTHUMB) && (!items || !(custom(h, dc, CDDS_ITEMPREPAINT, TBCD_THUMB, &t->th) & CDRF_SKIPDEFAULT))) {
        RECT th = t->th;
        FillRect(dc, &th, GetSysColorBrush(COLOR_3DFACE));
        DrawEdge(dc, &th, EDGE_RAISED, BF_RECT);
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
static void redraw(HWND h)
{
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
    if (!t->tip || !(style(h) & TBS_TOOLTIPS))
        return;
    TOOLINFOA ti;
    memset(&ti, 0, sizeof ti);
    ti.cbSize = sizeof ti;
    ti.hwnd = h;
    ti.uId = (UINT_PTR)h;
    ti.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
    if (!on) {
        SendMessageA(t->tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
        return;
    }
    char s[16];
    snprintf_(s, sizeof s, "%d", t->pos);
    ti.lpszText = s;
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

static void make_tip(HWND h, struct tk *t)
{
    t->tip = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                             CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, h, NULL, cc_inst, NULL);
    if (!t->tip)
        return;
    TOOLINFOA ti;
    memset(&ti, 0, sizeof ti);
    ti.cbSize = sizeof ti;
    ti.hwnd = h;
    ti.uId = (UINT_PTR)h;
    ti.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
    ti.lpszText = (LPSTR)"";
    SendMessageA(t->tip, TTM_ADDTOOLA, 0, (LPARAM)&ti);
    NMTOOLTIPSCREATED nm;
    nm.hwndToolTips = t->tip;
    cc_notify(h, NM_TOOLTIPSCREATED, &nm.hdr);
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
        place_thumb(h, t);
        InvalidateRect(h, NULL, FALSE);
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
    auto_tics(h, t);
    if (redraw_now)
        redraw(h);
}

/* the selection range only exists with TBS_ENABLESELRANGE */
static int has_sel(HWND h) { return (style(h) & TBS_ENABLESELRANGE) != 0; }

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
        t->thumblen = 20;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        t->unicode = cc_notifyformat(h);
        place_thumb(h, t);
        if (style(h) & TBS_TOOLTIPS)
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
        place_thumb(h, t);
        align_buddies(h, t);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ENABLE:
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
            t->drag_off = at - to_px(h, t, t->pos);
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
            tip_show(h, t, 0);
            notify(h, TB_THUMBPOSITION, t->pos);
            notify(h, TB_ENDTRACK, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (t->drag && (HWND)lp != h) {
            t->drag = 0;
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
        auto_tics(h, t);
        place_thumb(h, t);
        redraw(h);
        return 0;
    case TBM_SETTIC:
        if ((style(h) & TBS_NOTICKS) || (int)lp < t->min || (int)lp > t->max)
            return FALSE;
        add_tic(t, (int)lp);
        return TRUE;
    case TBM_CLEARTICS:
        t->ntics = 0;
        if (wp)
            redraw(h);
        return 0;
    case TBM_GETNUMTICS:
        return (style(h) & TBS_NOTICKS) ? 0 : t->ntics + 2;
    case TBM_GETPTICS:
        return (LRESULT)t->tics;
    case TBM_GETTIC:
        return (int)wp >= 0 && (int)wp < t->ntics ? t->tics[wp] : -1;
    case TBM_GETTICPOS:
        return (int)wp >= 0 && (int)wp < t->ntics ? tic_px(h, t, t->tics[wp]) : -1;
    case TBM_SETPAGESIZE: { int o = page_of(t); t->page = (int)lp; return o; }
    case TBM_GETPAGESIZE: return page_of(t);
    case TBM_SETLINESIZE: { int o = t->line; t->line = (int)lp; return o; }
    case TBM_GETLINESIZE: return t->line;
    /* the start is kept at or above the minimum, the end at or below the
     * maximum */
    case TBM_SETSEL:
        if (!has_sel(h))
            return 0;
        t->selmin = imax(t->min, (short)LOWORD(lp));
        t->selmax = imin(t->max, (short)HIWORD(lp));
        if (wp) redraw(h);
        return 0;
    case TBM_SETSELSTART:
        if (!has_sel(h))
            return 0;
        t->selmin = imax(t->min, (int)lp);
        if (wp) redraw(h);
        return 0;
    case TBM_SETSELEND:
        if (!has_sel(h))
            return 0;
        t->selmax = imin(t->max, (int)lp);
        if (wp) redraw(h);
        return 0;
    case TBM_GETSELSTART: return t->selmin;
    case TBM_GETSELEND: return t->selmax;
    case TBM_CLEARSEL:
        t->selmin = t->selmax = 0;
        if (wp) redraw(h);
        return 0;
    case TBM_GETTHUMBRECT:
        if (lp) *(RECT *)lp = t->th;
        return 0;
    case TBM_GETCHANNELRECT:
        if (lp) {
            channel_rect(h, (RECT *)lp);
            InflateRect((RECT *)lp, vert(h) ? 0 : -2, vert(h) ? -2 : 0);
        }
        return 0;
    case TBM_SETTHUMBLENGTH:
        if (style(h) & TBS_FIXEDLENGTH) {
            t->thumblen = imax(1, (int)wp);
            place_thumb(h, t);
        }
        redraw(h);
        return 0;
    case TBM_GETTHUMBLENGTH:
        return t->thumblen;
    case TBM_SETBUDDY: {
        int i = wp ? 0 : 1;
        HWND o = t->buddy[i];
        t->buddy[i] = (HWND)lp;
        align_buddies(h, t);
        redraw(h);
        return (LRESULT)o;
    }
    case TBM_GETBUDDY:
        return (LRESULT)t->buddy[wp ? 0 : 1];
    case TBM_SETTOOLTIPS:
        t->tip = (HWND)wp;
        return 0;
    case TBM_GETTOOLTIPS:
        return (LRESULT)t->tip;
    case TBM_SETTIPSIDE: {
        int o = t->tipside;
        t->tipside = (int)wp;
        return o;
    }
    case TBM_SETUNICODEFORMAT: {
        BOOL o = t->unicode;
        t->unicode = wp != 0;
        return o;
    }
    case TBM_GETUNICODEFORMAT:
        return t->unicode;
    }
    return DefWindowProcA(h, m, wp, lp);
}
