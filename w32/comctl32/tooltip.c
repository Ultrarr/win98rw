/* COMCTL32.DLL for win98rw: tooltips (tooltips_class32).
 *
 * Tools are added with TTM_ADDTOOL (a window, or a rectangle of one with
 * an id); the text is given, a string resource, or asked for with
 * TTN_NEEDTEXT (LPSTR_TEXTCALLBACK). The tooltip learns where the mouse
 * is from TTM_RELAYEVENT, or by itself for TTF_SUBCLASS tools (their
 * window procedure is chained through a window property). After the
 * mouse rests on a tool for the initial delay the tip shows below the
 * pointer, and hides after the auto-pop delay, when the mouse leaves or a
 * button is pressed. TTF_TRACK tools show only while TTM_TRACKACTIVATE is
 * on, at TTM_TRACKPOSITION. Every message has its ANSI and Unicode form;
 * tools keep ANSI text.
 *
 * Behaviour that programs see:
 * - TTM_GETTOOLINFO and TTM_ENUMTOOLS hand back the tool's text the way it
 *   was given: NULL, LPSTR_TEXTCALLBACK, a resource id, or the string
 *   copied into the caller's buffer (80 characters at most, as documented);
 * - TTM_GETTOOLINFO answers FALSE (after filling the structure) when
 *   cbSize is larger than the version 2 structure, as COMCTL32 4.7x does;
 * - the Unicode messages refuse structures larger than version 2;
 * - drawing sends NM_CUSTOMDRAW to the tool's window (id = the tool's id).
 *
 * Toolbars use the private message WM_USER+200 (show the window text at a
 * screen point).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#ifndef TTTOOLINFOA_V2_SIZE
#define TTTOOLINFOA_V2_SIZE 44
#endif
#define TEXTMAX 80                  /* documented size of lpszText buffers */

struct tool {
    UINT flags;
    HWND w;
    UINT_PTR id;
    RECT r;
    HINSTANCE inst;
    char *text;             /* own copy, or NULL for callback / resource / none */
    LPSTR orig;             /* LPSTR_TEXTCALLBACK, a resource id or NULL */
    LPARAM lp;
    int wide;               /* the tool's window wants TTN_NEEDTEXTW */
};
struct tt {
    struct tool *t;
    int n, cap;
    int active, cur, shown, tracking, trackpos_set;
    POINT trackpos;
    char text[1024];
    int maxw;
    HFONT font;
    COLORREF bk, fg;            /* CLR_DEFAULT: system info colours */
    RECT margin;
    int delay[4];               /* TTDT_*: -1 = default */
};

#define TIMER_SHOW 1
#define TIMER_HIDE 2
#define PROP_OLD "w98rw.ttold"
#define PROP_TIP "w98rw.ttwnd"

/* ----------------------------------------------------------- helpers */

static int delay(struct tt *t, int which)
{
    int d = t->delay[which];
    if (d >= 0)
        return d;
    int base = t->delay[TTDT_AUTOMATIC] >= 0 ? t->delay[TTDT_AUTOMATIC] : (int)GetDoubleClickTime();
    switch (which) {
    case TTDT_RESHOW: return base / 5;
    case TTDT_AUTOPOP: return base * 10;
    default: return base;
    }
}

static int find(struct tt *t, HWND w, UINT_PTR id)
{
    for (int i = 0; i < t->n; i++)
        if (t->t[i].w == w && t->t[i].id == id)
            return i;
    return -1;
}

static int find_ti(struct tt *t, const TOOLINFOA *ti)
{
    return ti ? find(t, ti->hwnd, ti->uId) : -1;
}

/* Who hears about a tool: its window, or the tooltip's owner. */
static HWND tool_owner(HWND h, struct tool *tl)
{
    return tl->w ? tl->w : GetWindow(h, GW_OWNER);
}

static char *wide_to_a(LPCWSTR s)
{
    int n = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
    char *a = mem_alloc((unsigned)imax(n, 1));
    if (a) {
        a[0] = 0;
        WideCharToMultiByte(CP_ACP, 0, s, -1, a, n, NULL, NULL);
    }
    return a;
}

static void set_tool_text(struct tool *tl, HINSTANCE inst, LPSTR s, int wide)
{
    mem_free(tl->text);
    tl->text = NULL;
    tl->orig = s;
    tl->inst = inst;
    if (wide && s == (LPSTR)LPSTR_TEXTCALLBACKW)
        tl->orig = LPSTR_TEXTCALLBACKA;
    else if (s && s != LPSTR_TEXTCALLBACKA && !IS_INTRESOURCE(s)) {
        tl->text = wide ? wide_to_a((LPCWSTR)s) : cc_strdup(s);
        tl->orig = NULL;
    }
}

/* The tool's text into buf (n bytes), asking the owner for a callback. */
static void tool_text(HWND h, struct tool *tl, char *buf, int n)
{
    buf[0] = 0;
    if (tl->text) {
        strncpy_(buf, tl->text, (unsigned)n);
    } else if (tl->orig == LPSTR_TEXTCALLBACKA) {
        HWND to = tool_owner(h, tl);
        if (tl->wide) {
            NMTTDISPINFOW di;
            memset(&di, 0, sizeof di);
            di.hdr.hwndFrom = h;
            di.hdr.idFrom = tl->id;
            di.hdr.code = TTN_NEEDTEXTW;
            di.lpszText = di.szText;
            di.uFlags = tl->flags;
            di.lParam = tl->lp;
            SendMessageA(to, WM_NOTIFY, tl->id, (LPARAM)&di);
            if (di.lpszText && IS_INTRESOURCE(di.lpszText))
                LoadStringA(di.hinst, (UINT)(UINT_PTR)di.lpszText, buf, n);
            else if (di.lpszText && di.lpszText != LPSTR_TEXTCALLBACKW)
                WideCharToMultiByte(CP_ACP, 0, di.lpszText, -1, buf, n, NULL, NULL);
        } else {
            NMTTDISPINFOA di;
            memset(&di, 0, sizeof di);
            di.hdr.hwndFrom = h;
            di.hdr.idFrom = tl->id;
            di.hdr.code = TTN_NEEDTEXTA;
            di.lpszText = di.szText;
            di.uFlags = tl->flags;
            di.lParam = tl->lp;
            SendMessageA(to, WM_NOTIFY, tl->id, (LPARAM)&di);
            if (di.lpszText && IS_INTRESOURCE(di.lpszText))
                LoadStringA(di.hinst, (UINT)(UINT_PTR)di.lpszText, buf, n);
            else if (di.lpszText && di.lpszText != LPSTR_TEXTCALLBACKA)
                strncpy_(buf, di.lpszText, (unsigned)n);
            /* TTF_DI_SETITEM: keep the answer */
            if ((di.uFlags & TTF_DI_SETITEM) && buf[0])
                set_tool_text(tl, tl->inst, buf, 0);
        }
    } else if (tl->orig && IS_INTRESOURCE(tl->orig)) {
        LoadStringA(tl->inst, (UINT)(UINT_PTR)tl->orig, buf, n);
    }
    buf[n - 1] = 0;
}

/* Copies at most TEXTMAX characters, like the original control; the
 * caller's buffer is not terminated when the text is that long. */
static void copy_out(struct tool *tl, LPSTR dst, int wide)
{
    if (!dst)
        return;
    const char *s = tl->text ? tl->text : "";
    if (wide) {
        WCHAR tmp[TEXTMAX + 1];
        int k = MultiByteToWideChar(CP_ACP, 0, s, -1, tmp, TEXTMAX + 1);
        if (k <= 0) { tmp[0] = 0; k = 1; }
        memcpy(dst, tmp, (unsigned)imin(k, TEXTMAX) * sizeof(WCHAR));
        if (k <= TEXTMAX)
            ((WCHAR *)dst)[k - 1] = 0;
        return;
    }
    int len = (int)strlen(s);
    memcpy(dst, s, (unsigned)imin(len, TEXTMAX));
    if (len < TEXTMAX)
        dst[len] = 0;
}

/* Fills a TOOLINFO from a tool; text as described at the top. */
static void fill_info(struct tool *tl, TOOLINFOA *ti, int wide)
{
    ti->uFlags = tl->flags;
    ti->hwnd = tl->w;
    ti->uId = tl->id;
    ti->rect = tl->r;
    ti->hinst = tl->inst;
    if (tl->text)
        copy_out(tl, ti->lpszText, wide);
    else if (tl->orig == LPSTR_TEXTCALLBACKA)
        ti->lpszText = wide ? (LPSTR)LPSTR_TEXTCALLBACKW : LPSTR_TEXTCALLBACKA;
    else
        ti->lpszText = tl->orig;
    if (ti->cbSize >= TTTOOLINFOA_V2_SIZE)
        ti->lParam = tl->lp;
}

/* ------------------------------------------------------------ showing */

static LRESULT custom(HWND h, struct tool *tl, HDC dc, DWORD stage, RECT *r)
{
    NMTTCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.hdr.hwndFrom = h;
    cd.nmcd.hdr.idFrom = tl->id;
    cd.nmcd.hdr.code = NM_CUSTOMDRAW;
    cd.nmcd.dwDrawStage = stage;
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = *r;
    cd.uDrawFlags = DT_NOPREFIX;
    return SendMessageA(tool_owner(h, tl), WM_NOTIFY, tl->id, (LPARAM)&cd);
}

static UINT text_flags(HWND h, struct tt *t)
{
    UINT f = t->maxw > 0 ? DT_WORDBREAK : DT_SINGLELINE;
    if (GetWindowLongA(h, GWL_STYLE) & TTS_NOPREFIX)
        f |= DT_NOPREFIX;
    return f | DT_EXPANDTABS;
}

/* the window size that shows the current text */
static SIZE bubble(HWND h, struct tt *t)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    RECT r = { 0, 0, t->maxw > 0 ? t->maxw : 400, 0 };
    DrawTextA(dc, t->text, -1, &r, DT_CALCRECT | text_flags(h, t));
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    r.right += t->margin.left + t->margin.right + 6;
    r.bottom += t->margin.top + t->margin.bottom + 2;
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongA(h, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(h, GWL_EXSTYLE));
    SIZE s = { r.right - r.left, r.bottom - r.top };
    return s;
}

static void place_and_show(HWND h, struct tt *t, int x, int y, int exact)
{
    SIZE s = bubble(h, t);
    if (!exact) {
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        if (x + s.cx > sw) x = sw - s.cx;
        if (y + s.cy > sh) y = y - s.cy - 24;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
    }
    SetWindowPos(h, HWND_TOPMOST, x, y, s.cx, s.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(h, NULL, TRUE);
    t->shown = 1;
}

static void hide(HWND h, struct tt *t)
{
    KillTimer(h, TIMER_HIDE);
    if (!t->shown)
        return;
    ShowWindow(h, SW_HIDE);
    t->shown = 0;
    if (t->cur >= 0 && t->cur < t->n) {
        NMHDR nm = { h, t->t[t->cur].id, TTN_POP };
        SendMessageA(tool_owner(h, &t->t[t->cur]), WM_NOTIFY, nm.idFrom, (LPARAM)&nm);
    }
}

/* Shows tool i near the pointer (or at its track position). */
static void show(HWND h, struct tt *t, int i, int x, int y, int exact)
{
    struct tool *tl = &t->t[i];
    tool_text(h, tl, t->text, sizeof t->text);
    if (!t->text[0])
        return;
    t->cur = i;
    NMHDR nm = { h, tl->id, TTN_SHOW };
    SIZE s = bubble(h, t);
    SetWindowPos(h, HWND_TOPMOST, x, y, s.cx, s.cy, SWP_NOACTIVATE);
    if (SendMessageA(tool_owner(h, tl), WM_NOTIFY, tl->id, (LPARAM)&nm)) {
        /* the owner placed it */
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        t->shown = 1;
    } else if ((tl->flags & TTF_CENTERTIP) && !exact) {
        RECT r = tl->r;
        if (tl->flags & TTF_IDISHWND)
            GetWindowRect((HWND)tl->id, &r);
        else
            MapWindowPoints(tl->w, NULL, (POINT *)&r, 2);
        place_and_show(h, t, (r.left + r.right - s.cx) / 2, r.bottom + 2, 0);
    } else
        place_and_show(h, t, x, y, exact);
}

/* the tool under screen point p, or -1 (track tools are never hit) */
static int tool_at(struct tt *t, POINT p)
{
    HWND w = WindowFromPoint(p);
    for (int i = 0; i < t->n; i++) {
        struct tool *tl = &t->t[i];
        if (tl->flags & TTF_TRACK)
            continue;
        if (tl->flags & TTF_IDISHWND) {
            if ((HWND)tl->id == w)
                return i;
            continue;
        }
        if (tl->w != w)
            continue;
        POINT c = p;
        ScreenToClient(w, &c);
        if (PtInRect(&tl->r, c))
            return i;
    }
    return -1;
}

static void relay(HWND h, struct tt *t, const MSG *m)
{
    if (!t->active || t->tracking)
        return;
    switch (m->message) {
    case WM_MOUSEMOVE: {
        POINT p;
        GetCursorPos(&p);
        int i = tool_at(t, p);
        if (i != t->cur || (!t->shown && i >= 0)) {
            int was = t->shown;
            if (i != t->cur)
                hide(h, t);
            t->cur = i;
            KillTimer(h, TIMER_SHOW);
            if (i >= 0)
                SetTimer(h, TIMER_SHOW, (UINT)imax(1, delay(t, was ? TTDT_RESHOW : TTDT_INITIAL)), NULL);
        }
        break;
    }
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_MOUSELEAVE:
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP:
        KillTimer(h, TIMER_SHOW);
        hide(h, t);
        t->cur = -1;
        break;
    }
}

static LRESULT WINAPI sub_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC old = (WNDPROC)GetPropA(w, PROP_OLD);
    HWND tip = (HWND)GetPropA(w, PROP_TIP);
    if (tip && ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_MOUSELEAVE)) {
        MSG msg = { w, m, wp, lp, 0, { 0, 0 } };
        SendMessageA(tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
        if (m == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, w, 0 };
            TrackMouseEvent(&tme);
        }
    }
    if (m == WM_NCDESTROY) {
        RemovePropA(w, PROP_OLD);
        RemovePropA(w, PROP_TIP);
        if (old)
            SetWindowLongA(w, GWL_WNDPROC, (LONG)old);
    }
    return old ? CallWindowProcA(old, w, m, wp, lp) : DefWindowProcA(w, m, wp, lp);
}

static void subclass(HWND h, HWND w)
{
    if (!w || GetPropA(w, PROP_OLD))
        return;
    SetPropA(w, PROP_TIP, (HANDLE)h);
    SetPropA(w, PROP_OLD, (HANDLE)SetWindowLongA(w, GWL_WNDPROC, (LONG)sub_proc));
}

/* -------------------------------------------------------- tool list */

static int add_tool(HWND h, struct tt *t, const TOOLINFOA *ti, int wide)
{
    if (!ti)
        return FALSE;
    if (wide && ti->cbSize > TTTOOLINFOA_V2_SIZE)
        return FALSE;
    if (t->n == t->cap) {
        int cap = t->cap ? t->cap * 2 : 8;
        struct tool *n = mem_alloc((unsigned)cap * sizeof *n);
        if (!n)
            return FALSE;
        if (t->t) {
            memcpy(n, t->t, (unsigned)t->n * sizeof *n);
            mem_free(t->t);
        }
        t->t = n;
        t->cap = cap;
    }
    struct tool *tl = &t->t[t->n++];
    memset(tl, 0, sizeof *tl);
    tl->flags = ti->uFlags;
    tl->w = ti->hwnd;
    tl->id = ti->uId;
    tl->r = ti->rect;
    if (ti->cbSize >= TTTOOLINFOA_V2_SIZE)
        tl->lp = ti->lParam;
    set_tool_text(tl, ti->hinst, ti->lpszText, wide);
    HWND own = tool_owner(h, tl);
    tl->wide = own && SendMessageA(own, WM_NOTIFYFORMAT, (WPARAM)h, NF_QUERY) == NFR_UNICODE;
    if (ti->uFlags & TTF_SUBCLASS)
        subclass(h, (ti->uFlags & TTF_IDISHWND) ? (HWND)ti->uId : ti->hwnd);
    return TRUE;
}

static void del_tool(HWND h, struct tt *t, int i)
{
    if (i < 0)
        return;
    if (t->cur == i)
        hide(h, t);
    mem_free(t->t[i].text);
    memmove(&t->t[i], &t->t[i + 1], (unsigned)(t->n - i - 1) * sizeof t->t[0]);
    t->n--;
    if (t->cur == i)
        t->cur = -1;
    else if (t->cur > i)
        t->cur--;
}

LRESULT WINAPI tooltip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tt *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    /* the Unicode forms share the ANSI code with a flag */
    int wide = 0;
    switch (m) {
    case TTM_ADDTOOLW: m = TTM_ADDTOOLA; wide = 1; break;
    case TTM_DELTOOLW: m = TTM_DELTOOLA; wide = 1; break;
    case TTM_NEWTOOLRECTW: m = TTM_NEWTOOLRECTA; wide = 1; break;
    case TTM_GETTOOLINFOW: m = TTM_GETTOOLINFOA; wide = 1; break;
    case TTM_SETTOOLINFOW: m = TTM_SETTOOLINFOA; wide = 1; break;
    case TTM_HITTESTW: m = TTM_HITTESTA; wide = 1; break;
    case TTM_GETTEXTW: m = TTM_GETTEXTA; wide = 1; break;
    case TTM_UPDATETIPTEXTW: m = TTM_UPDATETIPTEXTA; wide = 1; break;
    case TTM_ENUMTOOLSW: m = TTM_ENUMTOOLSA; wide = 1; break;
    case TTM_GETCURRENTTOOLW: m = TTM_GETCURRENTTOOLA; wide = 1; break;
    }
    TOOLINFOA *ti = (TOOLINFOA *)lp;
    if (wide && m != TTM_HITTESTA && ti && ti->cbSize > TTTOOLINFOA_V2_SIZE)
        return 0;
    switch (m) {
    case WM_NCCREATE: {
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        SET_DATA(h, t);
        t->active = 1;
        t->cur = -1;
        t->maxw = -1;
        t->bk = t->fg = CLR_DEFAULT;
        for (int i = 0; i < 4; i++)
            t->delay[i] = -1;
        /* A tooltip is always a popup. Asked for as one it keeps no border
         * or caption bits; made as an overlapped window it gets a thin
         * border. */
        DWORD st = (DWORD)GetWindowLongA(h, GWL_STYLE);
        if (((CREATESTRUCTA *)lp)->style & WS_POPUP)
            st &= ~(WS_CHILD | WS_MAXIMIZE | WS_BORDER | WS_DLGFRAME);
        else
            st = (st & ~(WS_CHILD | WS_MAXIMIZE | WS_DLGFRAME)) | WS_BORDER;
        SetWindowLongA(h, GWL_STYLE, (LONG)(st | WS_POPUP));
        return DefWindowProcA(h, m, wp, lp);
    }
    case WM_NCDESTROY:
        for (int i = 0; i < t->n; i++)
            mem_free(t->t[i].text);
        mem_free(t->t);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        struct tool *tl = t->cur >= 0 && t->cur < t->n ? &t->t[t->cur] : NULL;
        LRESULT cdr = tl ? custom(h, tl, dc, CDDS_PREPAINT, &r) : CDRF_DODEFAULT;
        if (!(cdr & CDRF_SKIPDEFAULT)) {
            HBRUSH bk = t->bk == CLR_DEFAULT ? GetSysColorBrush(COLOR_INFOBK) : CreateSolidBrush(t->bk);
            FillRect(dc, &r, bk);
            if (t->bk != CLR_DEFAULT)
                DeleteObject(bk);
            HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
            SetTextColor(dc, t->fg == CLR_DEFAULT ? GetSysColor(COLOR_INFOTEXT) : t->fg);
            SetBkMode(dc, TRANSPARENT);
            r.left += 3 + t->margin.left;
            r.right -= 3 + t->margin.right;
            r.top += 1 + t->margin.top;
            r.bottom -= 1 + t->margin.bottom;
            DrawTextA(dc, t->text, -1, &r, text_flags(h, t));
            SelectObject(dc, o);
        }
        if (tl && (cdr & CDRF_NOTIFYPOSTPAINT)) {
            GetClientRect(h, &r);
            custom(h, tl, dc, CDDS_POSTPAINT, &r);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_SHOW) {
            KillTimer(h, TIMER_SHOW);
            POINT p;
            GetCursorPos(&p);
            if (t->cur >= 0 && tool_at(t, p) == t->cur) {
                show(h, t, t->cur, p.x, p.y + 20, 0);
                if (t->shown && !(GetWindowLongA(h, GWL_STYLE) & TTS_NOANIMATE))
                    SetTimer(h, TIMER_HIDE, (UINT)imax(1, delay(t, TTDT_AUTOPOP)), NULL);
            }
        } else if (wp == TIMER_HIDE) {
            hide(h, t);
        }
        return 0;
    case WM_SETTEXT:
        strncpy_(t->text, lp ? (const char *)lp : "", sizeof t->text);
        return DefWindowProcA(h, m, wp, lp);
    case WM_SETFONT:
        t->font = (HFONT)wp;
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_USER + 200:         /* ours (toolbar): show the text at a point */
        place_and_show(h, t, (short)LOWORD(lp), (short)HIWORD(lp), 0);
        SetTimer(h, TIMER_HIDE, (UINT)imax(1, delay(t, TTDT_AUTOPOP)), NULL);
        return 0;

    case TTM_ACTIVATE:
        t->active = wp != 0;
        if (!t->active)
            hide(h, t);
        return 0;
    case TTM_ADDTOOLA:
        return add_tool(h, t, ti, wide);
    case TTM_DELTOOLA:
        del_tool(h, t, find_ti(t, ti));
        return 0;
    case TTM_NEWTOOLRECTA: {
        int i = find_ti(t, ti);
        if (i >= 0)
            t->t[i].r = ti->rect;
        return 0;
    }
    case TTM_UPDATETIPTEXTA: {
        int i = find_ti(t, ti);
        if (i >= 0) {
            set_tool_text(&t->t[i], ti->hinst, ti->lpszText, wide);
            if (t->shown && t->cur == i) {
                tool_text(h, &t->t[i], t->text, sizeof t->text);
                RECT wr;
                GetWindowRect(h, &wr);
                place_and_show(h, t, wr.left, wr.top, t->tracking);
            }
        }
        return 0;
    }
    case TTM_GETTEXTA: {
        int i = find_ti(t, ti);
        if (!ti || !ti->lpszText)
            return 0;
        char buf[1024];
        buf[0] = 0;
        if (i >= 0)
            tool_text(h, &t->t[i], buf, sizeof buf);
        struct tool tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.text = buf;
        copy_out(&tmp, ti->lpszText, wide);
        return 0;
    }
    case TTM_GETTOOLINFOA: {
        int i = find_ti(t, ti);
        if (i < 0)
            return FALSE;
        fill_info(&t->t[i], ti, wide);
        return ti->cbSize <= TTTOOLINFOA_V2_SIZE;
    }
    case TTM_SETTOOLINFOA: {
        /* TTF_SUBCLASS here does not subclass the window */
        int i = find_ti(t, ti);
        if (i >= 0) {
            t->t[i].flags = ti->uFlags;
            t->t[i].r = ti->rect;
            set_tool_text(&t->t[i], ti->hinst, ti->lpszText, wide);
            if (ti->cbSize >= TTTOOLINFOA_V2_SIZE)
                t->t[i].lp = ti->lParam;
        }
        return 0;
    }
    case TTM_ENUMTOOLSA:
        if ((int)wp < 0 || (int)wp >= t->n || !ti)
            return FALSE;
        fill_info(&t->t[wp], ti, wide);
        return TRUE;
    case TTM_GETCURRENTTOOLA:
        if (!t->shown || t->cur < 0 || t->cur >= t->n)
            return FALSE;
        if (ti) {
            struct tool *tl = &t->t[t->cur];
            ti->uFlags = tl->flags;
            ti->hwnd = tl->w;
            ti->uId = tl->id;
            ti->rect = tl->r;
            ti->hinst = tl->inst;
            if (ti->lpszText)
                copy_out(tl, ti->lpszText, wide);
        }
        return TRUE;
    case TTM_HITTESTA: {
        TTHITTESTINFOA *ht = (TTHITTESTINFOA *)lp;
        if (!ht)
            return FALSE;
        POINT p = ht->pt;
        ClientToScreen(ht->hwnd, &p);
        int i = tool_at(t, p);
        if (i < 0 || (t->t[i].w != ht->hwnd && !(t->t[i].flags & TTF_IDISHWND)))
            return FALSE;
        if (ht->ti.cbSize >= sizeof(TOOLINFOA) - 2 * sizeof(void *))
            fill_info(&t->t[i], &ht->ti, wide);
        return TRUE;
    }
    case TTM_GETTOOLCOUNT:
        return t->n;
    case TTM_RELAYEVENT:
        if (lp)
            relay(h, t, (const MSG *)lp);
        return 0;
    case TTM_WINDOWFROMPOINT:
        return lp ? (LRESULT)WindowFromPoint(*(POINT *)lp) : 0;
    case TTM_TRACKACTIVATE: {
        int i = find_ti(t, ti);
        if (wp && i >= 0 && (t->t[i].flags & TTF_TRACK)) {
            t->tracking = 1;
            KillTimer(h, TIMER_SHOW);
            hide(h, t);
            POINT p = t->trackpos;
            if (!t->trackpos_set)
                GetCursorPos(&p);
            show(h, t, i, p.x, p.y, (t->t[i].flags & TTF_ABSOLUTE) != 0);
        } else if (!wp) {
            t->tracking = 0;
            hide(h, t);
            t->cur = -1;
        }
        return 0;
    }
    case TTM_TRACKPOSITION:
        t->trackpos.x = (short)LOWORD(lp);
        t->trackpos.y = (short)HIWORD(lp);
        t->trackpos_set = 1;
        if (t->tracking && t->shown) {
            SIZE s = bubble(h, t);
            int x = t->trackpos.x, y = t->trackpos.y;
            if (t->cur >= 0 && !(t->t[t->cur].flags & TTF_ABSOLUTE))
                y += 20;
            SetWindowPos(h, HWND_TOPMOST, x, y, s.cx, s.cy, SWP_NOACTIVATE);
        }
        return 0;
    case TTM_UPDATE:
        if (t->shown && t->cur >= 0) {
            tool_text(h, &t->t[t->cur], t->text, sizeof t->text);
            RECT wr;
            GetWindowRect(h, &wr);
            place_and_show(h, t, wr.left, wr.top, 1);
        }
        return 0;
    case TTM_POP:
        hide(h, t);
        return 0;
    case TTM_SETMAXTIPWIDTH: {
        int o = t->maxw;
        t->maxw = (int)lp;
        return o;
    }
    case TTM_GETMAXTIPWIDTH:
        return t->maxw;
    case TTM_SETDELAYTIME:
        if (wp <= TTDT_INITIAL) {
            int v = (short)LOWORD(lp);
            if (wp == TTDT_AUTOMATIC) {
                t->delay[TTDT_RESHOW] = t->delay[TTDT_AUTOPOP] = t->delay[TTDT_INITIAL] = -1;
                t->delay[TTDT_AUTOMATIC] = v < 0 ? -1 : v;
            } else
                t->delay[wp] = v < 0 ? -1 : v;
        }
        return 0;
    case TTM_GETDELAYTIME:
        return wp <= TTDT_INITIAL ? delay(t, (int)wp) : 0;
    case TTM_SETTIPBKCOLOR:
        t->bk = (COLORREF)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TTM_SETTIPTEXTCOLOR:
        t->fg = (COLORREF)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TTM_GETTIPBKCOLOR:
        return t->bk == CLR_DEFAULT ? GetSysColor(COLOR_INFOBK) : t->bk;
    case TTM_GETTIPTEXTCOLOR:
        return t->fg == CLR_DEFAULT ? GetSysColor(COLOR_INFOTEXT) : t->fg;
    case TTM_SETMARGIN:
        if (lp)
            t->margin = *(RECT *)lp;
        return 0;
    case TTM_GETMARGIN:
        if (lp)
            *(RECT *)lp = t->margin;
        return 0;
    case TTM_GETBUBBLESIZE: {
        int i = find_ti(t, ti);
        if (i < 0)
            return 0;
        char save[sizeof t->text];
        memcpy(save, t->text, sizeof save);
        tool_text(h, &t->t[i], t->text, sizeof t->text);
        SIZE s = bubble(h, t);
        memcpy(t->text, save, sizeof save);
        return MAKELONG(s.cx, s.cy);
    }
    case TTM_ADJUSTRECT: {
        /* wp TRUE: text rectangle -> window rectangle; FALSE: back */
        RECT *r = (RECT *)lp;
        if (!r)
            return FALSE;
        RECT b = { 0, 0, 0, 0 };
        AdjustWindowRectEx(&b, (DWORD)GetWindowLongA(h, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(h, GWL_EXSTYLE));
        int l = 3 + t->margin.left - b.left, tp = 1 + t->margin.top - b.top;
        int rr = 3 + t->margin.right + b.right, bt = 1 + t->margin.bottom + b.bottom;
        if (wp) { r->left -= l; r->top -= tp; r->right += rr; r->bottom += bt; }
        else { r->left += l; r->top += tp; r->right -= rr; r->bottom -= bt; }
        return TRUE;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
