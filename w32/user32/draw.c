/* USER32.DLL for win98rw: system colours, rectangles, frames and edges,
 * text with tabs and grayed, DrawState.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------------------- system colours */

static COLORREF colors[31] = {
    RGB(192, 192, 192), RGB(0, 128, 128), RGB(0, 0, 128), RGB(128, 128, 128),      /* scrollbar, desktop, captions */
    RGB(192, 192, 192), RGB(255, 255, 255), RGB(0, 0, 0), RGB(0, 0, 0),            /* menu, window, frame, menu text */
    RGB(0, 0, 0), RGB(255, 255, 255), RGB(192, 192, 192), RGB(192, 192, 192),      /* window text, caption text, borders */
    RGB(128, 128, 128), RGB(0, 0, 128), RGB(255, 255, 255), RGB(192, 192, 192),    /* app workspace, highlight, 3D face */
    RGB(128, 128, 128), RGB(128, 128, 128), RGB(0, 0, 0), RGB(192, 192, 192),      /* shadow, gray text, button text, inactive caption text */
    RGB(255, 255, 255), RGB(0, 0, 0), RGB(192, 192, 192), RGB(0, 0, 0),            /* 3D highlight, dark shadow, light, info text */
    RGB(255, 255, 225), RGB(192, 192, 192), RGB(0, 0, 255), RGB(16, 132, 208),     /* info, -, hot light, gradient active */
    RGB(181, 181, 181), RGB(0, 0, 128), RGB(192, 192, 192),                         /* gradient inactive, menu highlight, menu bar */
};
static HBRUSH brushes[31];

COLORREF syscolor(int i) { return i >= 0 && i < 31 ? colors[i] : 0; }

HBRUSH sysbrush(int i)
{
    if (i < 0 || i >= 31)
        return NULL;
    if (!brushes[i] || GetObjectType(brushes[i]) != OBJ_BRUSH)
        brushes[i] = gdi_share(CreateSolidBrush(colors[i]));
    return brushes[i];
}

EXPORT DWORD WINAPI GetSysColor(int i) { return syscolor(i); }
EXPORT HBRUSH WINAPI GetSysColorBrush(int i) { return sysbrush(i); }
EXPORT BOOL WINAPI SetSysColors(int n, const INT *idx, const COLORREF *c)
{
    for (int i = 0; i < n; i++)
        if (idx[i] >= 0 && idx[i] < 31) {
            colors[idx[i]] = c[i];
            if (brushes[idx[i]]) {
                DeleteObject(brushes[idx[i]]);
                brushes[idx[i]] = NULL;
            }
        }
    InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

/* The first n colours and brushes for a time: what comes back takes them
 * away again, SetSysColorsTemp(NULL, NULL, it). Nothing is drawn again and
 * nobody is told. The colours of a program that ends without that go. */
static struct temp { struct temp *next; DWORD pid; COLORREF c[31]; HBRUSH b[31]; } *temps;
EXPORT DWORD WINAPI SetSysColorsTemp(const COLORREF *c, const HBRUSH *b, UINT n)
{
    if (c && b) {
        struct temp *t = mem_alloc(sizeof *t);
        if (!t)
            return 0;
        memcpy(t->c, colors, sizeof colors);
        memcpy(t->b, brushes, sizeof brushes);
        t->pid = ME();
        t->next = temps;
        temps = t;
        for (UINT i = 0; i < n && i < 31; i++)
            colors[i] = c[i], brushes[i] = b[i];
        return (DWORD)t;
    }
    for (struct temp *t = temps; t; t = t->next)
        if ((UINT)t == n) {
            memcpy(colors, t->c, sizeof colors);
            memcpy(brushes, t->b, sizeof brushes);
            while (temps) {             /* and those that were set on top of it */
                struct temp *k = temps;
                temps = k->next;
                mem_free(k);
                if (k == t)
                    break;
            }
            return TRUE;
        }
    return FALSE;
}
PROCESS_END void colours_end(DWORD pid)
{
    for (struct temp *t = temps, *low = NULL; ; t = t->next) {
        if (t && t->pid == pid)
            low = t;                    /* the oldest: what it found */
        if (!t) {
            if (low)
                SetSysColorsTemp(NULL, NULL, (UINT)low);
            return;
        }
    }
}

/* ------------------------------------------------------------ rectangles */

EXPORT BOOL WINAPI SetRect(RECT *r, int l, int t, int ri, int b) { if (!r) return FALSE; rc_set(r, l, t, ri, b); return TRUE; }
EXPORT BOOL WINAPI SetRectEmpty(RECT *r) { if (!r) return FALSE; rc_set(r, 0, 0, 0, 0); return TRUE; }
EXPORT BOOL WINAPI CopyRect(RECT *d, const RECT *s) { if (!d || !s) return FALSE; *d = *s; return TRUE; }
EXPORT BOOL WINAPI IsRectEmpty(const RECT *r) { return !r || rc_empty(r); }
EXPORT BOOL WINAPI EqualRect(const RECT *a, const RECT *b)
{
    return a && b && a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
EXPORT BOOL WINAPI PtInRect(const RECT *r, POINT p) { return r && rc_in(r, p.x, p.y); }
EXPORT BOOL WINAPI OffsetRect(RECT *r, int dx, int dy) { if (!r) return FALSE; rc_off(r, dx, dy); return TRUE; }
FRAME_CODE EXPORT BOOL WINAPI InflateRect(RECT *r, int dx, int dy)
{
    if (!r) return FALSE;
    r->left -= dx; r->right += dx; r->top -= dy; r->bottom += dy;
    return TRUE;
}
EXPORT BOOL WINAPI IntersectRect(RECT *d, const RECT *a, const RECT *b) { return rc_and(d, a, b); }
EXPORT BOOL WINAPI UnionRect(RECT *d, const RECT *a, const RECT *b) { rc_union(d, a, b); return !rc_empty(d); }
EXPORT BOOL WINAPI SubtractRect(RECT *d, const RECT *a, const RECT *b)
{
    RECT x, r = *a;                     /* d may be a or b */
    if (rc_and(&x, a, b)) {
        int high = x.top == r.top && x.bottom == r.bottom, wide = x.left == r.left && x.right == r.right;
        if (high && wide)
            rc_set(&r, 0, 0, 0, 0);
        else if (high) {
            if (x.left == r.left) r.left = x.right;
            else if (x.right == r.right) r.right = x.left;
        } else if (wide) {
            if (x.top == r.top) r.top = x.bottom;
            else if (x.bottom == r.bottom) r.bottom = x.top;
        }
    }
    *d = r;
    return !rc_empty(d);
}

/* --------------------------------------------------------------- drawing */

/* a brush, or a system colour + 1 */
static HBRUSH real_brush(HBRUSH b)
{
    if ((u32)b && (u32)b <= COLOR_GRADIENTINACTIVECAPTION + 1)
        return sysbrush((int)(u32)b - 1);
    return b;
}

/* What is no brush leaves the one selected in the DC (W98RW_GdiFill does the same). */

EXPORT_TURN int WINAPI FillRect(HDC dc, const RECT *r, HBRUSH b)
{
    USER_TURN;
    b = real_brush(b);
    if (gdi_fill)
        return gdi_fill(dc, r, b);
    HBRUSH o = GetObjectType(b) == OBJ_BRUSH ? SelectObject(dc, b) : NULL;
    PatBlt(dc, r->left, r->top, rc_w(r), rc_h(r), PATCOPY);
    if (o)
        SelectObject(dc, o);
    return 1;
}

FRAME_CODE EXPORT_TURN int WINAPI FrameRect(HDC dc, const RECT *r, HBRUSH b)
{
    USER_TURN;
    /* one 0 wide has its sides, as on Windows 98 SE */
    if (r->right < r->left || r->bottom <= r->top || GetObjectType(b) != OBJ_BRUSH)
        return 0;
    RECT e[4];
    rc_set(&e[0], r->left, r->top, r->right, r->top + 1);
    rc_set(&e[1], r->left, r->bottom - 1, r->right, r->bottom);
    rc_set(&e[2], r->left, r->top + 1, r->left + 1, r->bottom - 1);     /* without the corners */
    rc_set(&e[3], r->right - 1, r->top + 1, r->right, r->bottom - 1);
    for (int i = 0; i < (rc_h(r) > 2 ? 4 : 2); i++)
        FillRect(dc, &e[i], b);
    return 1;
}

EXPORT_TURN BOOL WINAPI InvertRect(HDC dc, const RECT *r)
{
    USER_TURN;
    return PatBlt(dc, r->left, r->top, rc_w(r), rc_h(r), DSTINVERT);
}

HBRUSH chess_brush(int first)
{
    static const WORD rows[9] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
    HBITMAP m = CreateBitmap(8, 8, 1, 1, rows + first);
    HBRUSH b = CreatePatternBrush(m);
    DeleteObject(m);
    return b;
}

EXPORT_TURN BOOL WINAPI DrawFocusRect(HDC dc, const RECT *r)
{
    USER_TURN;
    /* PATINVERT with a grey brush in the DC's two colours, which are black
     * and white for every other pixel to be inverted, at the DC's brush
     * origin, so frames side by side agree, as on Windows 98 */
    if (gdi_focus && gdi_focus(dc, r))
        return TRUE;
    int w = rc_w(r), h = rc_h(r);
    if (w < 0 || h <= 0)
        return TRUE;
    HBRUSH p = chess_brush(0);
    HGDIOBJ o = SelectObject(dc, p);
    PatBlt(dc, r->left, r->top, w, 1, PATINVERT);
    PatBlt(dc, r->left, r->bottom - 1, w, 1, PATINVERT);
    PatBlt(dc, r->left, r->top + 1, 1, h - 2, PATINVERT);
    PatBlt(dc, r->right - 1, r->top + 1, 1, h - 2, PATINVERT);
    SelectObject(dc, o);
    DeleteObject(p);
    return TRUE;
}

static void hline(HDC dc, int x0, int x1, int y, int c)
{
    if (x1 > x0) { RECT r; rc_set(&r, x0, y, x1, y + 1); FillRect(dc, &r, sysbrush(c)); }
}
static void vline(HDC dc, int x, int y0, int y1, int c)
{
    if (y1 > y0) { RECT r; rc_set(&r, x, y0, x + 1, y1); FillRect(dc, &r, sysbrush(c)); }
}

/* one border: top/left in colour a, bottom/right in colour b */
static void border(HDC dc, RECT *r, int a, int b, UINT f)
{
    if (f & BF_TOP) hline(dc, r->left, r->right, r->top, a);
    if (f & BF_LEFT) vline(dc, r->left, r->top, r->bottom, a);
    if (f & BF_BOTTOM) hline(dc, r->left, r->right, r->bottom - 1, b);
    if (f & BF_RIGHT) vline(dc, r->right - 1, r->top, r->bottom, b);
    if (f & BF_TOP) r->top++;
    if (f & BF_LEFT) r->left++;
    if (f & BF_BOTTOM) r->bottom--;
    if (f & BF_RIGHT) r->right--;
}

FRAME_CODE void draw_edge(HDC dc, RECT *rc, UINT edge, UINT f)
{
    RECT r = *rc;
    if (f & BF_MONO) {
        if (edge & (BDR_RAISEDOUTER | BDR_SUNKENOUTER)) border(dc, &r, COLOR_WINDOWFRAME, COLOR_WINDOWFRAME, f);
        if (edge & (BDR_RAISEDINNER | BDR_SUNKENINNER)) border(dc, &r, COLOR_WINDOW, COLOR_WINDOW, f);
    } else if (f & BF_FLAT) {
        if (edge & (BDR_RAISEDOUTER | BDR_SUNKENOUTER)) border(dc, &r, COLOR_BTNSHADOW, COLOR_BTNSHADOW, f);
        if (edge & (BDR_RAISEDINNER | BDR_SUNKENINNER)) border(dc, &r, COLOR_BTNFACE, COLOR_BTNFACE, f);
    } else {
        /* soft edges have the two light and the two dark colours the other
         * way round; an edge both raised and sunken is none, and one like
         * that outside has nothing inside either */
        int soft = (f & BF_SOFT) != 0, light = soft ? COLOR_BTNHIGHLIGHT : COLOR_3DLIGHT, high = soft ? COLOR_3DLIGHT : COLOR_BTNHIGHLIGHT;
        int dark = soft ? COLOR_3DDKSHADOW : COLOR_BTNSHADOW, darkest = soft ? COLOR_BTNSHADOW : COLOR_3DDKSHADOW;
        UINT out = edge & BDR_OUTER, in = out == BDR_OUTER ? 0 : edge & BDR_INNER;
        if (out == BDR_RAISEDOUTER) border(dc, &r, light, COLOR_3DDKSHADOW, f);
        else if (out == BDR_SUNKENOUTER) border(dc, &r, dark, COLOR_BTNHIGHLIGHT, f);
        if (in == BDR_RAISEDINNER) border(dc, &r, high, COLOR_BTNSHADOW, f);
        else if (in == BDR_SUNKENINNER) border(dc, &r, darkest, COLOR_3DLIGHT, f);
    }
    if (f & BF_MIDDLE)
        FillRect(dc, &r, sysbrush(COLOR_BTNFACE));
    if (f & BF_ADJUST)
        *rc = r;
}

EXPORT_TURN BOOL WINAPI DrawEdge(HDC dc, RECT *r, UINT edge, UINT f)
{
    USER_TURN;
    draw_edge(dc, r, edge, f);
    return TRUE;
}

void draw_button_face(HDC dc, const RECT *rc, int pressed, int focus)
{
    RECT r = *rc;
    if (pressed) {
        FrameRect(dc, &r, sysbrush(COLOR_WINDOWFRAME));
        InflateRect(&r, -1, -1);
        FrameRect(dc, &r, sysbrush(COLOR_BTNSHADOW));
        InflateRect(&r, -1, -1);
        FillRect(dc, &r, sysbrush(COLOR_BTNFACE));
        return;
    }
    if (focus) {
        FrameRect(dc, &r, sysbrush(COLOR_WINDOWFRAME));
        InflateRect(&r, -1, -1);
    }
    draw_edge(dc, &r, EDGE_RAISED, BF_RECT | BF_MIDDLE);
}

/* ---------------------------------------- text with tabs (DrawText: text.c) */

/* text is measured with the DC's font: proportional faces have a width
 * for each character */
static int ext(HDC dc, const char *b, int k)
{
    SIZE z;
    if (k <= 0 || !GetTextExtentPoint32A(dc, b, k, &z))
        return 0;
    return z.cx;
}

static int tab_w(HDC dc)
{
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    return 8 * (tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : 8);
}

/* The text or the caller's picture goes into a monochrome bitmap, every
 * second pixel is taken away in a chessboard, and the rest is painted
 * with the brush. The DC's text colours and mode play no part (Windows 98
 * SE; NULL means the brush selected into the DC). */
EXPORT_TURN BOOL WINAPI GrayStringA(HDC dc, HBRUSH b, GRAYSTRINGPROC fn, LPARAM lp, int n, int x, int y, int w, int h)
{
    USER_TURN;
    if (!n)
        n = (int)strlen((LPCSTR)lp);
    if (!w || !h) {
        SIZE s = { 0, 0 };
        GetTextExtentPoint32A(dc, (LPCSTR)lp, n, &s);
        w = w ? w : s.cx;
        h = h ? h : s.cy;
    }
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateBitmap(w, h, 1, 1, NULL);
    HGDIOBJ obm = SelectObject(m, bm);
    SelectObject(m, GetCurrentObject(dc, OBJ_FONT));
    PatBlt(m, 0, 0, w, h, WHITENESS);
    BOOL ok = fn ? fn(m, lp, n) : TextOutA(m, 0, 0, (LPCSTR)lp, n);
    if (ok || n != -1) {            /* -1 and FALSE: shown, not grayed */
        HBRUSH cbr = chess_brush(0), o = SelectObject(m, cbr);
        SetTextColor(m, RGB(0, 0, 0));
        SetBkColor(m, RGB(255, 255, 255));
        PatBlt(m, 0, 0, w, h, 0x00FA0089);      /* DPo */
        SelectObject(m, o);
        DeleteObject(cbr);
    }
    COLORREF tc = SetTextColor(dc, RGB(0, 0, 0)), bk = SetBkColor(dc, RGB(255, 255, 255));
    HGDIOBJ ob = b ? SelectObject(dc, b) : NULL;
    BitBlt(dc, x, y, w, h, m, 0, 0, 0x00B8074A);    /* PSDPxax: the brush where the bitmap is black */
    if (ob)
        SelectObject(dc, ob);
    SetTextColor(dc, tc);
    SetBkColor(dc, bk);
    SelectObject(m, obm);
    DeleteDC(m);
    DeleteObject(bm);
    return ok;
}

/* the next tab stop after cx (relative to org): one entry repeats, more
 * are positions; past them, or with none, every 8 average characters */
static int next_tab(HDC dc, int cx, int org, int nt, const INT *tabs)
{
    int d = cx - org;
    if (nt == 1 && tabs && tabs[0] > 0)
        return org + (d / tabs[0] + 1) * tabs[0];
    for (int i = 0; nt > 1 && tabs && i < nt; i++)
        if (tabs[i] > d)
            return org + tabs[i];
    int tw = tab_w(dc);
    return org + (d / tw + 1) * tw;
}

static LONG tabbed(HDC dc, int x, int y, LPCSTR s, int n, int nt, const INT *tabs, int org, int out)
{
    int cx = x, a = 0;
    for (int i = 0; i <= n; i++) {
        if (i < n && s[i] != '\t')
            continue;
        if (out && i > a)
            TextOutA(dc, cx, y, s + a, i - a);
        cx += ext(dc, s + a, i - a);
        if (i < n)
            cx = next_tab(dc, cx, org, nt, tabs);
        a = i + 1;
    }
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    return MAKELONG(cx - x, tm.tmHeight);
}

EXPORT_TURN LONG WINAPI TabbedTextOutA(HDC dc, int x, int y, LPCSTR s, int n, int nt, const INT *tabs, int org)
{
    USER_TURN;
    return tabbed(dc, x, y, s, n, nt, tabs, org, 1);
}
EXPORT_TURN DWORD WINAPI GetTabbedTextExtentA(HDC dc, LPCSTR s, int n, int nt, const INT *t)
{
    USER_TURN;
    return (DWORD)tabbed(dc, 0, 0, s, n, nt, t, 0, 0);
}

/* ---------------------------------------------------------- DrawState */

static void state_content(HDC dc, UINT kind, DRAWSTATEPROC fn, LPARAM lp, WPARAM wp, int x, int y, int cx, int cy)
{
    switch (kind) {
    case DST_TEXT:
    case DST_PREFIXTEXT: {
        RECT r = { x, y, x + cx, y + cy };
        DrawTextA(dc, (LPCSTR)lp, wp ? (int)wp : -1, &r,
                  DT_LEFT | DT_TOP | DT_SINGLELINE | (kind == DST_TEXT ? DT_NOPREFIX : 0));
        break;
    }
    case DST_ICON:
        DrawIconEx(dc, x, y, (HICON)lp, cx, cy, 0, NULL, DI_NORMAL);
        break;
    case DST_BITMAP: {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, (HBITMAP)lp);
        BitBlt(dc, x, y, cx, cy, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        break;
    }
    case DST_COMPLEX:
        if (fn) {
            POINT org;
            SetViewportOrgEx(dc, x, y, &org);
            fn(dc, lp, wp, cx, cy);
            SetViewportOrgEx(dc, org.x, org.y, NULL);
        }
        break;
    }
}

EXPORT_TURN BOOL WINAPI DrawStateA(HDC dc, HBRUSH br, DRAWSTATEPROC fn, LPARAM lp, WPARAM wp,
                              int x, int y, int cx, int cy, UINT flags)
{
    USER_TURN;
    UINT kind = flags & 0x000F, st = flags & 0x7FF0;
    if (kind == DST_ICON)
        icon_size((HICON)lp, &cx, &cy);
    else if (!cx || !cy) {
        if (kind == DST_TEXT || kind == DST_PREFIXTEXT) {
            SIZE s;
            GetTextExtentPoint32A(dc, (LPCSTR)lp, wp ? (int)wp : (int)strlen((LPCSTR)lp), &s);
            if (!cx) cx = s.cx;
            if (!cy) cy = s.cy;
        } else if (kind == DST_BITMAP) {
            BITMAP b;
            if (GetObjectA((HBITMAP)lp, sizeof b, &b)) {
                if (!cx) cx = b.bmWidth;
                if (!cy) cy = b.bmHeight;
            }
        }
    }
    if (!(st & (DSS_DISABLED | DSS_UNION | DSS_MONO))) {
        state_content(dc, kind, fn, lp, wp, x, y, cx, cy);
        return TRUE;
    }
    if ((kind == DST_TEXT || kind == DST_PREFIXTEXT) && (st & DSS_DISABLED)) {
        int mode = SetBkMode(dc, TRANSPARENT);
        COLORREF c = SetTextColor(dc, syscolor(COLOR_3DHILIGHT));
        state_content(dc, kind, fn, lp, wp, x + 1, y + 1, cx, cy);
        SetTextColor(dc, syscolor(COLOR_3DSHADOW));
        state_content(dc, kind, fn, lp, wp, x, y, cx, cy);
        SetTextColor(dc, c);
        SetBkMode(dc, mode);
        return TRUE;
    }
    /* other images: draw into a monochrome mask, then paint the set
     * pixels (embossed when disabled, with the brush when DSS_MONO) */
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateBitmap(cx, cy, 1, 1, NULL);
    HGDIOBJ ob = SelectObject(m, bm);
    PatBlt(m, 0, 0, cx, cy, WHITENESS);
    SetTextColor(m, RGB(0, 0, 0));
    SetBkMode(m, TRANSPARENT);
    state_content(m, kind, fn, lp, wp, 0, 0, cx, cy);
    COLORREF ot = SetTextColor(dc, RGB(0, 0, 0));
    COLORREF ok = SetBkColor(dc, RGB(255, 255, 255));
    HBRUSH b1 = st & DSS_DISABLED ? sysbrush(COLOR_3DHILIGHT) : br ? br : sysbrush(COLOR_WINDOWTEXT);
    HGDIOBJ obr = SelectObject(dc, b1);
    if (st & DSS_DISABLED) {
        BitBlt(dc, x + 1, y + 1, cx, cy, m, 0, 0, 0x00B8074A);   /* PSDPxax: brush where the mask is 0 */
        SelectObject(dc, sysbrush(COLOR_3DSHADOW));
    }
    BitBlt(dc, x, y, cx, cy, m, 0, 0, 0x00B8074A);
    SelectObject(dc, obr);
    SetTextColor(dc, ot);
    SetBkColor(dc, ok);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
    return TRUE;
}
