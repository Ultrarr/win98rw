/* USER32.DLL for win98rw: system colours, rectangles, text
 * drawing, 3D edges, wsprintf, character helpers, cursors and icons (until
 * resources), the clipboard.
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
        brushes[i] = CreateSolidBrush(colors[i]);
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
EXPORT BOOL WINAPI InflateRect(RECT *r, int dx, int dy)
{
    if (!r) return FALSE;
    r->left -= dx; r->right += dx; r->top -= dy; r->bottom += dy;
    return TRUE;
}
EXPORT BOOL WINAPI IntersectRect(RECT *d, const RECT *a, const RECT *b) { return rc_and(d, a, b); }
EXPORT BOOL WINAPI UnionRect(RECT *d, const RECT *a, const RECT *b) { rc_union(d, a, b); return !rc_empty(d); }
EXPORT BOOL WINAPI SubtractRect(RECT *d, const RECT *a, const RECT *b)
{
    RECT x;
    *d = *a;
    if (!rc_and(&x, a, b))
        return !rc_empty(d);
    if (x.top == a->top && x.bottom == a->bottom) {
        if (x.left == a->left) d->left = x.right;
        else if (x.right == a->right) d->right = x.left;
    } else if (x.left == a->left && x.right == a->right) {
        if (x.top == a->top) d->top = x.bottom;
        else if (x.bottom == a->bottom) d->bottom = x.top;
    }
    return !rc_empty(d);
}

/* --------------------------------------------------------------- drawing */

static HBRUSH real_brush(HBRUSH b)
{
    if ((u32)b && (u32)b <= 31)
        return sysbrush((int)(u32)b - 1);
    return b;
}

EXPORT_TURN int WINAPI FillRect(HDC dc, const RECT *r, HBRUSH b)
{
    USER_TURN;
    b = real_brush(b);
    if (gdi_fill)
        return gdi_fill(dc, r, b);
    HBRUSH o = SelectObject(dc, b);
    PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, PATCOPY);
    SelectObject(dc, o);
    return 1;
}

EXPORT_TURN int WINAPI FrameRect(HDC dc, const RECT *r, HBRUSH b)
{
    USER_TURN;
    if (rc_empty(r))
        return 0;
    RECT e[4];
    rc_set(&e[0], r->left, r->top, r->right, r->top + 1);
    rc_set(&e[1], r->left, r->bottom - 1, r->right, r->bottom);
    rc_set(&e[2], r->left, r->top, r->left + 1, r->bottom);
    rc_set(&e[3], r->right - 1, r->top, r->right, r->bottom);
    for (int i = 0; i < 4; i++)
        FillRect(dc, &e[i], b);
    return 1;
}

EXPORT_TURN BOOL WINAPI InvertRect(HDC dc, const RECT *r)
{
    USER_TURN;
    return PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, DSTINVERT);
}

EXPORT_TURN BOOL WINAPI DrawFocusRect(HDC dc, const RECT *r)
{
    USER_TURN;
    /* PATINVERT with a grey brush in the DC's two colours, which are black
     * and white for every other pixel to be inverted, at the DC's brush
     * origin, so frames side by side agree, as on Windows 98 */
    static const WORD grey[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    if (gdi_focus && gdi_focus(dc, r))
        return TRUE;
    int w = r->right - r->left, h = r->bottom - r->top;
    if (w < 0 || h <= 0)
        return TRUE;
    HBITMAP b = CreateBitmap(8, 8, 1, 1, grey);
    HBRUSH p = CreatePatternBrush(b);
    HGDIOBJ o = SelectObject(dc, p);
    PatBlt(dc, r->left, r->top, w, 1, PATINVERT);
    PatBlt(dc, r->left, r->bottom - 1, w, 1, PATINVERT);
    PatBlt(dc, r->left, r->top + 1, 1, h - 2, PATINVERT);
    PatBlt(dc, r->right - 1, r->top + 1, 1, h - 2, PATINVERT);
    SelectObject(dc, o);
    DeleteObject(p);
    DeleteObject(b);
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

void draw_edge(HDC dc, RECT *rc, UINT edge, UINT f)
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

EXPORT_TURN BOOL WINAPI DrawFrameControl(HDC dc, RECT *r, UINT type, UINT state)
{
    USER_TURN;
    if (type == DFC_BUTTON) {
        if ((state & 0x1F) == DFCS_BUTTONPUSH) {
            draw_button_face(dc, r, (state & DFCS_PUSHED) != 0, 0);
            return TRUE;
        }
        RECT b = *r;
        int s = imin(r->right - r->left, r->bottom - r->top);
        if (s > 13) s = 13;
        b.right = b.left + s; b.bottom = b.top + s;
        draw_edge(dc, &b, EDGE_SUNKEN, BF_RECT | BF_ADJUST);
        FillRect(dc, &b, sysbrush(state & DFCS_INACTIVE ? COLOR_BTNFACE : COLOR_WINDOW));
        if (state & DFCS_CHECKED) {
            if ((state & 0x1F) == DFCS_BUTTONRADIO || (state & 0x1F) == DFCS_BUTTONRADIOIMAGE) {
                RECT d = b;
                InflateRect(&d, -2, -2);
                FillRect(dc, &d, sysbrush(COLOR_WINDOWTEXT));
            } else {
                HPEN p = CreatePen(PS_SOLID, 1, syscolor(COLOR_WINDOWTEXT)), o = SelectObject(dc, p);
                for (int i = 0; i < 3; i++) {
                    MoveToEx(dc, b.left + 1, b.top + 3 + i, NULL);
                    LineTo(dc, b.left + 3, b.top + 5 + i);
                    LineTo(dc, b.left + 8, b.top + i);
                }
                SelectObject(dc, o);
                DeleteObject(p);
            }
        }
        return TRUE;
    }
    if (type == DFC_CAPTION || type == DFC_SCROLL) {
        int pressed = (state & DFCS_PUSHED) != 0, kind = state & 0x1F;
        draw_button_face(dc, r, pressed, 0);
        if (type == DFC_SCROLL && (kind <= DFCS_SCROLLRIGHT || kind == DFCS_SCROLLCOMBOBOX))
            sb_arrow(dc, r, kind <= DFCS_SCROLLRIGHT ? kind : 1, !(state & DFCS_INACTIVE), pressed);
        return TRUE;
    }
    return FALSE;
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
    static const WORD chess[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };    /* 1: taken away */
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
        HBITMAP cb = CreateBitmap(8, 8, 1, 1, chess);
        HBRUSH cbr = CreatePatternBrush(cb), o = SelectObject(m, cbr);
        SetTextColor(m, RGB(0, 0, 0));
        SetBkColor(m, RGB(255, 255, 255));
        PatBlt(m, 0, 0, w, h, 0x00FA0089);      /* DPo */
        SelectObject(m, o);
        DeleteObject(cbr);
        DeleteObject(cb);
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

/* --------------------------------------------------------------- wsprintf */

EXPORT_TURN int WINAPI wvsprintfA(LPSTR out, LPCSTR f, va_list ap)
{
    USER_TURN;
    char *o = out;
    const int max = 1024;
    for (; *f && o - out < max - 1; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        int left = 0, zero = 0, alt = 0, w = 0, prec = -1, longw = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        if (*f == '.') { prec = 0; f++; while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        if (*f == 'l' || *f == 'h') { longw = *f == 'l'; f++; }
        char tmp[40];
        const char *s = tmp;
        int n = 0;
        switch (*f) {
        case 'c': tmp[0] = (char)va_arg(ap, int); n = 1; break;
        case 'C': tmp[0] = (char)va_arg(ap, int); n = 1; break;
        case 's':
            if (longw) {
                const WCHAR *ws = va_arg(ap, const WCHAR *);
                if (!ws) ws = L"(null)";
                char *t = tmp;
                while (*ws && t - tmp < 39) *t++ = (char)*ws++;
                n = (int)(t - tmp);
                break;
            }
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            n = (int)strlen(s);
            if (prec >= 0 && n > prec) n = prec;
            break;
        case 'S': {
            const WCHAR *ws = va_arg(ap, const WCHAR *);
            if (!ws) ws = L"(null)";
            char *t = tmp;
            while (*ws && t - tmp < 39) *t++ = (char)*ws++;
            n = (int)(t - tmp);
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            unsigned v = va_arg(ap, unsigned);
            int neg = 0;
            unsigned base = (*f == 'x' || *f == 'X') ? 16 : 10;
            if ((*f == 'd' || *f == 'i') && (int)v < 0) { neg = 1; v = -v; }
            char d[16];
            int k = 0;
            do { unsigned g = v % base; d[k++] = (char)(g < 10 ? '0' + g : (*f == 'X' ? 'A' : 'a') + g - 10); v /= base; } while (v);
            while (prec > k) d[k++] = '0';
            if (alt && base == 16) { d[k++] = *f; d[k++] = '0'; }
            if (neg) d[k++] = '-';
            for (int j = 0; j < k; j++) tmp[j] = d[k - 1 - j];
            n = k;
            if (zero && !left && w > n) {
                int pad = w - n, sgn = neg ? 1 : 0;
                memmove(tmp + sgn + pad, tmp + sgn, (unsigned)(n - sgn));
                for (int j = 0; j < pad; j++) tmp[sgn + j] = '0';
                n = w;
            }
            break;
        }
        case 'p': {
            unsigned v = va_arg(ap, unsigned);
            for (int j = 0; j < 8; j++) { unsigned g = v >> (28 - 4 * j) & 15; tmp[j] = (char)(g < 10 ? '0' + g : 'A' + g - 10); }
            n = 8;
            break;
        }
        case '%': tmp[0] = '%'; n = 1; break;
        case 0: f--; continue;
        default: tmp[0] = *f; n = 1; break;
        }
        int pad = w > n ? w - n : 0;
        if (!left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
        for (int j = 0; j < n && o - out < max - 1; j++) *o++ = s[j];
        if (left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
    }
    *o = 0;
    return (int)(o - out);
}

EXPORT_TURN int WINAPIV wsprintfA(LPSTR out, LPCSTR f, ...)
{
    USER_TURN;
    va_list ap;
    va_start(ap, f);
    int r = wvsprintfA(out, f, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------ characters */

/* the case and type tables of the ANSI code page, from our KERNEL32
 * (W98RW_NlsTables, nls.c); Latin-1 rules without it */
struct nls_tables { u8 upper[256], lower[256]; u16 ctype[256]; };
static const struct nls_tables *nls;
static const struct nls_tables *tables(void)
{
    static struct nls_tables own;
    if (nls)
        return nls;
    const struct nls_tables *(WINAPI *fn)(void) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_NlsTables");
    if (fn && (nls = fn()))
        return nls;
    for (int c = 0; c < 256; c++) {
        int up = (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7);
        int lo = (c >= 'a' && c <= 'z') || (c >= 0xDF && c != 0xF7);
        own.upper[c] = (u8)((c >= 'a' && c <= 'z') || (c >= 0xE0 && c != 0xF7 && c != 0xFF) ? c - 32 : c);
        own.lower[c] = (u8)(up && c != 0xDF ? c + 32 : c);
        own.ctype[c] = (u16)((up ? C1_UPPER | C1_ALPHA : 0) | (lo ? C1_LOWER | C1_ALPHA : 0) |
                             (c >= '0' && c <= '9' ? C1_DIGIT : 0));
    }
    return nls = &own;
}
static int is_up(u8 c) { return (tables()->ctype[c] & C1_UPPER) != 0; }
static int is_lo(u8 c) { return (tables()->ctype[c] & C1_LOWER) != 0; }
static u8 to_up(u8 c) { return tables()->upper[c]; }
static u8 to_lo(u8 c) { return tables()->lower[c]; }

EXPORT LPSTR WINAPI CharUpperA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_up((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_up((u8)*p);
    return s;
}
EXPORT LPSTR WINAPI CharLowerA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_lo((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_lo((u8)*p);
    return s;
}
EXPORT DWORD WINAPI CharUpperBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_up((u8)s[i]); return n; }
EXPORT DWORD WINAPI CharLowerBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_lo((u8)s[i]); return n; }
EXPORT LPSTR WINAPI CharNextA(LPCSTR s) { return (LPSTR)(*s ? s + 1 : s); }
EXPORT LPSTR WINAPI CharPrevA(LPCSTR start, LPCSTR s) { return (LPSTR)(s > start ? s - 1 : start); }
EXPORT LPSTR WINAPI CharNextExA(WORD cp, LPCSTR s, DWORD f) { return CharNextA(s); }
EXPORT BOOL WINAPI IsCharAlphaA(CHAR c) { return (tables()->ctype[(u8)c] & C1_ALPHA) != 0; }
EXPORT BOOL WINAPI IsCharAlphaNumericA(CHAR c) { return (tables()->ctype[(u8)c] & (C1_ALPHA | C1_DIGIT)) != 0; }
EXPORT BOOL WINAPI IsCharUpperA(CHAR c) { return is_up((u8)c); }
EXPORT BOOL WINAPI IsCharLowerA(CHAR c) { return is_lo((u8)c); }

/* ANSI <-> OEM code page, through Unicode (KERNEL32) */
static void cp_convert(UINT from, UINT to, LPCSTR s, LPSTR d, DWORD n)
{
    WCHAR w[256];
    while (n) {
        int k = n > 256 ? 256 : (int)n;
        MultiByteToWideChar(from, 0, s, k, w, k);
        WideCharToMultiByte(to, 0, w, k, d, k, NULL, NULL);
        s += k, d += k, n -= (DWORD)k;
    }
}
EXPORT BOOL WINAPI CharToOemBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_ACP, CP_OEMCP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI OemToCharBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_OEMCP, CP_ACP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI CharToOemA(LPCSTR s, LPSTR d) { return s && CharToOemBuffA(s, d, strlen(s) + 1); }
EXPORT BOOL WINAPI OemToCharA(LPCSTR s, LPSTR d) { return s && OemToCharBuffA(s, d, strlen(s) + 1); }

/* The sound of the event for t (the registry's sound scheme) through
 * WINMM, else the default sound; when neither plays, a beep on the PC
 * speaker (KERNEL32's W98RW_SpeakerTone), as the SDK describes it.
 * 0FFFFFFFFh asks for the speaker beep alone. */
EXPORT BOOL WINAPI MessageBeep(UINT t)
{
    if (!beep_wanted())                 /* SPI_SETBEEP */
        return TRUE;
    if (t != 0xFFFFFFFFu) {
        const char *a = t == MB_ICONHAND ? "SystemHand" : t == MB_ICONQUESTION ? "SystemQuestion" :
                        t == MB_ICONEXCLAMATION ? "SystemExclamation" :
                        t == MB_ICONASTERISK ? "SystemAsterisk" : "SystemDefault";
        HMODULE w = LoadLibraryA("WINMM.DLL");
        BOOL (WINAPI *play)(LPCSTR, HMODULE, DWORD) = w ? (void *)GetProcAddress(w, "PlaySoundA") : NULL;
        if (play && play(a, NULL, 0x00010000 | 0x0001))     /* SND_ALIAS | SND_ASYNC */
            return TRUE;
    }
    BOOL (WINAPI *tone)(DWORD, DWORD) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SpeakerTone");
    if (tone)
        tone(880, 150);
    return TRUE;
}

/* ------------------------------------------------------------- clipboard
 * One clipboard for all processes (USER32's data is shared): up to 16
 * formats, the memory ones copied to the shared heap, the GDI ones
 * (bitmap, palette, metafiles) kept as handles, which GDI32 shares.
 * As the SDK describes: the window that empties the clipboard owns it;
 * SetClipboardData with no handle promises the format (WM_RENDERFORMAT
 * when it is asked for, WM_RENDERALLFORMATS when the owner goes,
 * WM_DESTROYCLIPBOARD when it is emptied again); CF_TEXT, CF_OEMTEXT and
 * CF_UNICODETEXT are made from each other on request; a clipboard viewer
 * chain gets WM_DRAWCLIPBOARD after a change. */

#define NCLIP 16
static struct { UINT fmt; HANDLE h; u8 promised; } clip[NCLIP];
static int clip_open;
static DWORD clip_pid;                  /* the process that has it open */
static DWORD clip_tid;              /* the thread that has it open */
static HWND clip_opener, clip_owner, clip_viewer;
static u8 clip_changed;
static DWORD clip_seq;

static int gdi_format(UINT f)
{
    return f == CF_BITMAP || f == CF_PALETTE || f == CF_ENHMETAFILE || f == CF_METAFILEPICT ||
           f == CF_DSPBITMAP || f == CF_DSPENHMETAFILE || f == CF_DSPMETAFILEPICT;
}

static void clip_drop(int i)
{
    if (clip[i].h) {
        if (gdi_format(clip[i].fmt))
            clip[i].fmt == CF_ENHMETAFILE || clip[i].fmt == CF_DSPENHMETAFILE ? DeleteEnhMetaFile(clip[i].h)
                                                                              : DeleteObject(clip[i].h);
        else
            mem_free(clip[i].h);
    }
    clip[i].fmt = 0;
    clip[i].h = NULL;
    clip[i].promised = 0;
}

static int clip_find(UINT f)
{
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt == f)
            return i;
    return -1;
}

EXPORT BOOL WINAPI OpenClipboard(HWND h)
{
    if (clip_open && clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    clip_open = 1;
    clip_tid = GetCurrentThreadId();
    clip_pid = GetCurrentProcessId();
    clip_opener = h;
    return TRUE;
}

/* a process (tid 0) or a thread ended with the clipboard open: others get it */
PROCESS_END void clip_end(DWORD pid, DWORD tid)
{
    if (clip_open && (tid ? clip_tid == tid : clip_pid == pid))
        clip_open = 0;
}

EXPORT BOOL WINAPI CloseClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return FALSE;
    }
    clip_open = 0;
    clip_tid = 0;
    if (clip_changed) {
        clip_changed = 0;
        if (clip_viewer && IsWindow(clip_viewer))
            SendMessageA(clip_viewer, WM_DRAWCLIPBOARD, 0, 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI EmptyClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return FALSE;
    }
    if (clip_owner && IsWindow(clip_owner))
        SendMessageA(clip_owner, WM_DESTROYCLIPBOARD, 0, 0);
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt)
            clip_drop(i);
    clip_owner = clip_opener;
    clip_changed = 1;
    clip_seq++;
    return TRUE;
}

EXPORT HANDLE WINAPI SetClipboardData(UINT f, HANDLE h)
{
    if (!f || (!clip_open && !h)) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int k = clip_find(f);
    if (k < 0)
        k = clip_find(0);
    if (k < 0) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    HANDLE c = NULL;
    if (h && gdi_format(f) && f != CF_METAFILEPICT && f != CF_DSPMETAFILEPICT)
        c = h;                      /* the GDI object itself goes to the clipboard */
    else if (h) {                   /* memory: copied where every process reads it */
        SIZE_T n = GlobalSize(h);
        if (n == (SIZE_T)-1)
            n = 0;
        c = mem_alloc((unsigned)n);
        if (!c)
            return NULL;
        memcpy(c, GlobalLock(h), (unsigned)n);
        GlobalUnlock(h);
        GlobalFree(h);
    }
    if (clip[k].fmt == f)
        clip_drop(k);
    clip[k].fmt = f;
    clip[k].h = c;
    clip[k].promised = !h;
    clip_changed = 1;
    clip_seq++;
    return c ? c : h;
}

/* CF_TEXT, CF_OEMTEXT and CF_UNICODETEXT from one another */
static HANDLE clip_text(UINT want)
{
    static const UINT order[3] = { CF_UNICODETEXT, CF_TEXT, CF_OEMTEXT };
    for (int j = 0; j < 3; j++) {
        int i = order[j] == want ? -1 : clip_find(order[j]);
        if (i < 0 || !clip[i].h)
            continue;
        UINT from = order[j];
        WCHAR *w;
        int wn;
        if (from == CF_UNICODETEXT) {
            w = clip[i].h;
            wn = lstrlenW(w) + 1;
        } else {
            const char *s = clip[i].h;
            UINT cp = from == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            wn = MultiByteToWideChar(cp, 0, s, -1, NULL, 0);
            if (!(w = mem_alloc((unsigned)wn * 2)))
                return NULL;
            MultiByteToWideChar(cp, 0, s, -1, w, wn);
        }
        void *out;
        unsigned n;
        if (want == CF_UNICODETEXT) {
            n = (unsigned)wn * 2;
            if ((out = mem_alloc(n)))
                memcpy(out, w, n);
        } else {
            UINT cp = want == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            n = (unsigned)WideCharToMultiByte(cp, 0, w, wn, NULL, 0, NULL, NULL);
            if ((out = mem_alloc(n ? n : 1)))
                WideCharToMultiByte(cp, 0, w, wn, out, (int)n, NULL, NULL);
        }
        if (w != clip[i].h)
            mem_free(w);
        int k = clip_find(0);
        if (!out || k < 0) {
            mem_free(out);
            return NULL;
        }
        clip[k].fmt = want;         /* kept until the clipboard is emptied */
        clip[k].h = out;
        return out;
    }
    return NULL;
}

EXPORT HANDLE WINAPI GetClipboardData(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int i = clip_find(f);
    if (i >= 0 && clip[i].promised && clip_owner && IsWindow(clip_owner)) {
        clip_open = 0;              /* the owner opens it to put the data */
        SendMessageA(clip_owner, WM_RENDERFORMAT, f, 0);
        clip_open = 1;
        clip_tid = GetCurrentThreadId();
        i = clip_find(f);
    }
    if (i >= 0)
        return clip[i].h;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_text(f);
    return NULL;
}

EXPORT BOOL WINAPI IsClipboardFormatAvailable(UINT f)
{
    if (clip_find(f) >= 0)
        return TRUE;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_find(CF_TEXT) >= 0 || clip_find(CF_OEMTEXT) >= 0 || clip_find(CF_UNICODETEXT) >= 0;
    return FALSE;
}
EXPORT int WINAPI CountClipboardFormats(void) { int n = 0; for (int i = 0; i < NCLIP; i++) n += clip[i].fmt != 0; return n; }
EXPORT UINT WINAPI EnumClipboardFormats(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return 0;
    }
    int found = f == 0;
    for (int i = 0; i < NCLIP; i++) {
        if (!clip[i].fmt) continue;
        if (found) return clip[i].fmt;
        if (clip[i].fmt == f) found = 1;
    }
    SetLastError(ERROR_SUCCESS);
    return 0;
}
EXPORT int WINAPI GetPriorityClipboardFormat(UINT *list, int n)
{
    if (!CountClipboardFormats())
        return 0;
    for (int i = 0; i < n; i++)
        if (IsClipboardFormatAvailable(list[i]))
            return (int)list[i];
    return -1;
}
EXPORT HWND WINAPI GetClipboardOwner(void) { return clip_owner && IsWindow(clip_owner) ? clip_owner : NULL; }
EXPORT HWND WINAPI GetOpenClipboardWindow(void) { return clip_open ? clip_opener : NULL; }
EXPORT DWORD WINAPI GetClipboardSequenceNumber(void) { return clip_seq; }

EXPORT int WINAPI GetClipboardFormatNameA(UINT f, LPSTR out, int n)
{
    const char *s = f >= 0xC000 ? regmsg_name(f) : NULL;
    if (!s || !out || n <= 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    lstrcpynA(out, s, n);
    return lstrlenA(out);
}

/* the clipboard viewer chain: each viewer passes WM_DRAWCLIPBOARD and
 * WM_CHANGECBCHAIN on to the one SetClipboardViewer gave it */
EXPORT HWND WINAPI SetClipboardViewer(HWND h)
{
    HWND prev = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    clip_viewer = h;
    if (h)
        SendMessageA(h, WM_DRAWCLIPBOARD, 0, 0);
    return prev;
}
EXPORT HWND WINAPI GetClipboardViewer(void) { return clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL; }
EXPORT BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND v = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    if (v == remove)
        clip_viewer = next;
    else if (v)
        SendMessageA(v, WM_CHANGECBCHAIN, (WPARAM)remove, (LPARAM)next);
    return TRUE;
}

/* wnd.c: window w is destroyed: promised formats are rendered first, the
 * viewer chain loses it */
void clip_window_gone(HWND w)
{
    if (w == clip_owner) {
        int promised = 0;
        for (int i = 0; i < NCLIP; i++)
            promised |= clip[i].fmt && clip[i].promised;
        if (promised && !clip_open) {
            SendMessageA(w, WM_RENDERALLFORMATS, 0, 0);
            clip_open = 0;
        }
        for (int i = 0; i < NCLIP; i++)
            if (clip[i].fmt && clip[i].promised)
                clip_drop(i);
        clip_owner = NULL;
    }
    if (w == clip_viewer)
        clip_viewer = NULL;
    if (w == clip_opener && clip_open)
        clip_open = 0;
}
