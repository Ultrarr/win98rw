/* COMCTL32.DLL for win98rw: the trackbar (msctls_trackbar32).
 *
 * Horizontal or TBS_VERT, a channel, a thumb, tick marks (TBS_AUTOTICKS
 * every TBM_SETTICFREQ, or TBM_SETTIC), a selection range
 * (TBS_ENABLESELRANGE). Dragging the thumb sends WM_HSCROLL/WM_VSCROLL
 * TB_THUMBTRACK, then TB_THUMBPOSITION and TB_ENDTRACK; a click beside
 * it pages; arrows, Page Up/Down, Home and End move it from the keyboard.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define MAXTICS 64
struct tk {
    int min, max, pos, page, line, freq;
    int selmin, selmax;
    int tics[MAXTICS], ntics;
    int drag, drag_off;
    HWND buddy[2];
};

#define TH 10           /* thumb thickness along the channel */

static int vert(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & TBS_VERT) != 0; }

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
    return a + (int)((long long)(v - t->min) * (b - a) / (t->max - t->min));
}

static int from_px(HWND h, struct tk *t, int px)
{
    int a, b;
    span(h, &a, &b);
    if (b <= a)
        return t->min;
    int v = t->min + (int)(((long long)(px - a) * (t->max - t->min) + (b - a) / 2) / (b - a));
    return imax(t->min, imin(t->max, v));
}

static void thumb_rect(HWND h, struct tk *t, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    int p = to_px(h, t, t->pos);
    if (vert(h))
        SetRect(r, c.right / 2 - 9, p - TH / 2, c.right / 2 + 9, p + TH / 2);
    else
        SetRect(r, p - TH / 2, c.bottom / 2 - 9, p + TH / 2, c.bottom / 2 + 9);
}

static void paint(HWND h, struct tk *t)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HBRUSH bg = (HBRUSH)SendMessageA(GetParent(h), WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h);
    FillRect(dc, &c, bg ? bg : GetSysColorBrush(COLOR_3DFACE));
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int a, b;
    span(h, &a, &b);
    RECT ch;
    if (vert(h))
        SetRect(&ch, c.right / 2 - 2, a - 2, c.right / 2 + 2, b + 2);
    else
        SetRect(&ch, a - 2, c.bottom / 2 - 2, b + 2, c.bottom / 2 + 2);
    DrawEdge(dc, &ch, EDGE_SUNKEN, BF_RECT);
    if ((st & TBS_ENABLESELRANGE) && t->selmax > t->selmin) {
        RECT s = ch;
        InflateRect(&s, -2, -2);
        if (vert(h)) { s.top = to_px(h, t, t->selmin); s.bottom = to_px(h, t, t->selmax); }
        else { s.left = to_px(h, t, t->selmin); s.right = to_px(h, t, t->selmax); }
        FillRect(dc, &s, GetSysColorBrush(COLOR_HIGHLIGHT));
    }
    if (!(st & TBS_NOTICKS)) {
        HGDIOBJ op = SelectObject(dc, GetStockObject(BLACK_PEN));
        int both = (st & TBS_BOTH) != 0, other = (st & TBS_TOP) != 0;   /* TBS_TOP == TBS_LEFT */
        for (int pass = 0; pass < 2; pass++) {
            int side = pass == 0 ? (other ? 0 : 1) : (other ? 1 : 0);
            if (pass == 1 && !both)
                break;
            for (int k = 0; ; k++) {
                int v;
                if (st & TBS_AUTOTICKS) {
                    if (t->freq <= 0) break;
                    v = t->min + k * t->freq;
                    if (v > t->max) break;
                } else {
                    if (k > t->ntics + 1) break;
                    v = k == 0 ? t->min : k == 1 ? t->max : t->tics[k - 2];
                }
                int p = to_px(h, t, v);
                if (vert(h)) {
                    int x = side ? c.right / 2 + 11 : c.right / 2 - 14;
                    MoveToEx(dc, x, p, NULL);
                    LineTo(dc, x + 3, p);
                } else {
                    int y = side ? c.bottom / 2 + 11 : c.bottom / 2 - 14;
                    MoveToEx(dc, p, y, NULL);
                    LineTo(dc, p, y + 3);
                }
            }
        }
        SelectObject(dc, op);
    }
    if (!(st & TBS_NOTHUMB)) {
        RECT th;
        thumb_rect(h, t, &th);
        FillRect(dc, &th, GetSysColorBrush(COLOR_3DFACE));
        DrawEdge(dc, &th, EDGE_RAISED, BF_RECT);
    }
    if (GetFocus() == h) {
        RECT f = c;
        DrawFocusRect(dc, &f);
    }
    EndPaint(h, &ps);
}

static void notify(HWND h, int code, int pos)
{
    SendMessageA(GetParent(h), vert(h) ? WM_VSCROLL : WM_HSCROLL, MAKEWPARAM(code, pos), (LPARAM)h);
}

static void set_pos(HWND h, struct tk *t, int v, int code)
{
    v = imax(t->min, imin(t->max, v));
    if (v == t->pos && code != TB_ENDTRACK)
        return;
    t->pos = v;
    InvalidateRect(h, NULL, TRUE);
    if (code >= 0) {
        notify(h, code, (code == TB_THUMBTRACK || code == TB_THUMBPOSITION) ? v : 0);
    }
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
        t->page = 20;
        t->line = 1;
        t->freq = 1;
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_PAINT:
        paint(h, t);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        POINT p = { GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp) };
        RECT th;
        thumb_rect(h, t, &th);
        InflateRect(&th, 2, 2);
        int at = vert(h) ? p.y : p.x;
        if (PtInRect(&th, p)) {
            t->drag = 1;
            t->drag_off = at - to_px(h, t, t->pos);
            SetCapture(h);
        } else {
            int cur = to_px(h, t, t->pos);
            set_pos(h, t, t->pos + (at < cur ? -t->page : t->page), at < cur ? TB_PAGEUP : TB_PAGEDOWN);
            notify(h, TB_ENDTRACK, 0);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (t->drag) {
            int at = vert(h) ? GET_Y_LPARAM_(lp) : GET_X_LPARAM_(lp);
            set_pos(h, t, from_px(h, t, at - t->drag_off), TB_THUMBTRACK);
        }
        return 0;
    case WM_LBUTTONUP:
        if (t->drag) {
            t->drag = 0;
            ReleaseCapture();
            notify(h, TB_THUMBPOSITION, t->pos);
            notify(h, TB_ENDTRACK, 0);
        }
        return 0;
    case WM_KEYDOWN: {
        int code = -1, v = t->pos;
        switch (wp) {
        case VK_LEFT: case VK_UP: v -= t->line; code = TB_LINEUP; break;
        case VK_RIGHT: case VK_DOWN: v += t->line; code = TB_LINEDOWN; break;
        case VK_PRIOR: v -= t->page; code = TB_PAGEUP; break;
        case VK_NEXT: v += t->page; code = TB_PAGEDOWN; break;
        case VK_HOME: v = t->min; code = TB_TOP; break;
        case VK_END: v = t->max; code = TB_BOTTOM; break;
        default: return DefWindowProcA(h, m, wp, lp);
        }
        set_pos(h, t, v, code);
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
    case TBM_SETPOS:
        t->pos = imax(t->min, imin(t->max, (int)lp));
        if (wp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_SETRANGE:
        t->min = (short)LOWORD(lp);
        t->max = (short)HIWORD(lp);
        goto clamp;
    case TBM_SETRANGEMIN:
        t->min = (int)lp;
        goto clamp;
    case TBM_SETRANGEMAX:
        t->max = (int)lp;
    clamp:
        if (t->max < t->min)
            t->max = t->min;
        t->pos = imax(t->min, imin(t->max, t->pos));
        if (wp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_SETTICFREQ:
        t->freq = (int)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_SETTIC:
        if (t->ntics < MAXTICS && (int)lp > t->min && (int)lp < t->max)
            t->tics[t->ntics++] = (int)lp;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TBM_CLEARTICS:
        t->ntics = 0;
        if (wp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_GETNUMTICS:
        return (GetWindowLongA(h, GWL_STYLE) & TBS_NOTICKS) ? 0 :
               (GetWindowLongA(h, GWL_STYLE) & TBS_AUTOTICKS) && t->freq > 0 ? (t->max - t->min) / t->freq + 1 : t->ntics + 2;
    case TBM_GETTIC:
        return (int)wp >= 0 && (int)wp < t->ntics ? t->tics[wp] : -1;
    case TBM_SETPAGESIZE: { int o = t->page; t->page = (int)lp; return o; }
    case TBM_GETPAGESIZE: return t->page;
    case TBM_SETLINESIZE: { int o = t->line; t->line = (int)lp; return o; }
    case TBM_GETLINESIZE: return t->line;
    case TBM_SETSEL:
        t->selmin = (short)LOWORD(lp);
        t->selmax = (short)HIWORD(lp);
        if (wp) InvalidateRect(h, NULL, TRUE);
        return 0;
    case TBM_SETSELSTART: t->selmin = (int)lp; if (wp) InvalidateRect(h, NULL, TRUE); return 0;
    case TBM_SETSELEND: t->selmax = (int)lp; if (wp) InvalidateRect(h, NULL, TRUE); return 0;
    case TBM_GETSELSTART: return t->selmin;
    case TBM_GETSELEND: return t->selmax;
    case TBM_CLEARSEL: t->selmin = t->selmax = 0; if (wp) InvalidateRect(h, NULL, TRUE); return 0;
    case TBM_GETTHUMBRECT:
        if (lp) thumb_rect(h, t, (RECT *)lp);
        return 0;
    case TBM_GETCHANNELRECT: {
        RECT c;
        GetClientRect(h, &c);
        int a, b;
        span(h, &a, &b);
        if (lp) {
            if (vert(h)) SetRect((RECT *)lp, c.right / 2 - 2, a, c.right / 2 + 2, b);
            else SetRect((RECT *)lp, a, c.bottom / 2 - 2, b, c.bottom / 2 + 2);
        }
        return 0;
    }
    case TBM_SETTHUMBLENGTH: case TBM_GETTHUMBLENGTH:
        return 20;
    case TBM_SETBUDDY: {
        HWND o = t->buddy[wp ? 0 : 1];
        t->buddy[wp ? 0 : 1] = (HWND)lp;
        return (LRESULT)o;
    }
    case TBM_GETBUDDY:
        return (LRESULT)t->buddy[wp ? 0 : 1];
    case TBM_SETTOOLTIPS: case TBM_GETTOOLTIPS: case TBM_SETTIPSIDE:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
