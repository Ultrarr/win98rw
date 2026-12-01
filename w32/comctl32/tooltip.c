/* COMCTL32.DLL for win98rw: tooltips (tooltips_class32).
 *
 * Tools are added with TTM_ADDTOOL (a window, or a rectangle of one with
 * an id); the text is given, a string resource, or asked for with
 * TTN_NEEDTEXT (LPSTR_TEXTCALLBACK). The tooltip learns where the mouse
 * is from TTM_RELAYEVENT, or by itself for TTF_SUBCLASS tools (their
 * window procedure is chained through a window property). After the
 * mouse rests 500 ms on a tool the tip shows below the pointer and hides
 * when the mouse leaves or a button is pressed. Toolbars use the private
 * message WM_USER+200 (show the window text at a screen point).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define MAXTOOLS 64
struct tool {
    UINT flags;
    HWND w;
    UINT_PTR id;
    RECT r;
    HINSTANCE inst;
    char *text;             /* own copy, or NULL for callback / resource */
    LPSTR orig;             /* LPSTR_TEXTCALLBACK or a resource id */
    LPARAM lp;
};
struct tt {
    struct tool t[MAXTOOLS];
    int n, active, cur, shown;
    char text[256];
    int maxw;
    HFONT font;
};

#define TIMER_SHOW 1
#define TIMER_HIDE 2
#define PROP_OLD "w98rw.ttold"
#define PROP_TIP "w98rw.ttwnd"

static int find(struct tt *t, HWND w, UINT_PTR id)
{
    for (int i = 0; i < t->n; i++)
        if (t->t[i].w == w && t->t[i].id == id)
            return i;
    return -1;
}

static void size_and_show(HWND h, struct tt *t, int x, int y)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    RECT r = { 0, 0, t->maxw > 0 ? t->maxw : 400, 0 };
    DrawTextA(dc, t->text, -1, &r, DT_CALCRECT | DT_NOPREFIX | (t->maxw > 0 ? DT_WORDBREAK : DT_SINGLELINE));
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    int w = r.right + 8, ht = r.bottom + 4;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (x + w > sw) x = sw - w;
    if (y + ht > sh) y = y - ht - 24;
    if (x < 0) x = 0;
    SetWindowPos(h, HWND_TOPMOST, x, y, w, ht, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(h, NULL, TRUE);
    t->shown = 1;
}

static int tool_text(HWND h, struct tt *t, int i)
{
    struct tool *tl = &t->t[i];
    t->text[0] = 0;
    if (tl->text) {
        strncpy_(t->text, tl->text, sizeof t->text);
    } else if (tl->orig == LPSTR_TEXTCALLBACKA) {
        NMTTDISPINFOA di;
        memset(&di, 0, sizeof di);
        di.hdr.hwndFrom = h;
        di.hdr.idFrom = tl->id;
        di.hdr.code = TTN_NEEDTEXTA;
        di.lpszText = di.szText;
        di.uFlags = tl->flags;
        di.lParam = tl->lp;
        SendMessageA(tl->w, WM_NOTIFY, tl->id, (LPARAM)&di);
        if (IS_INTRESOURCE(di.lpszText) && di.lpszText)
            LoadStringA(di.hinst, (UINT)(UINT_PTR)di.lpszText, t->text, sizeof t->text);
        else if (di.lpszText)
            strncpy_(t->text, di.lpszText, sizeof t->text);
    } else if (tl->orig && IS_INTRESOURCE(tl->orig)) {
        LoadStringA(tl->inst, (UINT)(UINT_PTR)tl->orig, t->text, sizeof t->text);
    }
    return t->text[0] != 0;
}

/* the tool under screen point p, or -1 */
static int tool_at(struct tt *t, POINT p)
{
    HWND w = WindowFromPoint(p);
    for (int i = 0; i < t->n; i++) {
        struct tool *tl = &t->t[i];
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
    if (!t->active)
        return;
    switch (m->message) {
    case WM_MOUSEMOVE: {
        POINT p;
        GetCursorPos(&p);
        int i = tool_at(t, p);
        if (i != t->cur) {
            t->cur = i;
            if (t->shown) {
                ShowWindow(h, SW_HIDE);
                t->shown = 0;
            }
            KillTimer(h, TIMER_SHOW);
            if (i >= 0)
                SetTimer(h, TIMER_SHOW, 500, NULL);
        }
        break;
    }
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_MOUSELEAVE:
        KillTimer(h, TIMER_SHOW);
        if (t->shown) {
            ShowWindow(h, SW_HIDE);
            t->shown = 0;
        }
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

static void set_tool_text(struct tool *tl, HINSTANCE inst, LPSTR s)
{
    mem_free(tl->text);
    tl->text = NULL;
    tl->orig = s;
    tl->inst = inst;
    if (s && s != LPSTR_TEXTCALLBACKA && !IS_INTRESOURCE(s))
        tl->text = cc_strdup(s);
}

LRESULT WINAPI tooltip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tt *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        SET_DATA(h, t);
        t->active = 1;
        t->cur = -1;
        /* a tooltip is a bordered popup above everything */
        SetWindowLongA(h, GWL_STYLE, (GetWindowLongA(h, GWL_STYLE) & ~WS_CHILD) | WS_POPUP | WS_BORDER);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        for (int i = 0; i < t->n; i++)
            mem_free(t->t[i].text);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        FillRect(dc, &r, GetSysColorBrush(COLOR_INFOBK));
        HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
        SetTextColor(dc, GetSysColor(COLOR_INFOTEXT));
        InflateRect(&r, -3, -1);
        cc_text(dc, t->text, &r, DT_NOPREFIX | (t->maxw > 0 ? DT_WORDBREAK : DT_SINGLELINE | DT_VCENTER), 0);
        SelectObject(dc, o);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_SHOW) {
            KillTimer(h, TIMER_SHOW);
            POINT p;
            GetCursorPos(&p);
            if (t->cur >= 0 && tool_at(t, p) == t->cur && tool_text(h, t, t->cur)) {
                size_and_show(h, t, p.x, p.y + 20);
                SetTimer(h, TIMER_HIDE, 5000, NULL);
            }
        } else if (wp == TIMER_HIDE) {
            KillTimer(h, TIMER_HIDE);
            ShowWindow(h, SW_HIDE);
            t->shown = 0;
        }
        return 0;
    case WM_SETTEXT:
        strncpy_(t->text, lp ? (const char *)lp : "", sizeof t->text);
        return TRUE;
    case WM_SETFONT:
        t->font = (HFONT)wp;
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_USER + 200:         /* ours (toolbar): show the text at a point */
        size_and_show(h, t, (short)LOWORD(lp), (short)HIWORD(lp));
        SetTimer(h, TIMER_HIDE, 5000, NULL);
        return 0;

    case TTM_ACTIVATE:
        t->active = wp != 0;
        if (!t->active && t->shown) {
            ShowWindow(h, SW_HIDE);
            t->shown = 0;
        }
        return 0;
    case TTM_ADDTOOLA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        if (!ti || t->n >= MAXTOOLS)
            return FALSE;
        struct tool *tl = &t->t[t->n++];
        memset(tl, 0, sizeof *tl);
        tl->flags = ti->uFlags;
        tl->w = ti->hwnd;
        tl->id = ti->uId;
        tl->r = ti->rect;
        if (ti->cbSize >= sizeof(TOOLINFOA) - sizeof(void *))
            tl->lp = ti->lParam;
        set_tool_text(tl, ti->hinst, ti->lpszText);
        if (ti->uFlags & TTF_SUBCLASS)
            subclass(h, (ti->uFlags & TTF_IDISHWND) ? (HWND)ti->uId : ti->hwnd);
        return TRUE;
    }
    case TTM_DELTOOLA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i >= 0) {
            mem_free(t->t[i].text);
            memmove(&t->t[i], &t->t[i + 1], (unsigned)(t->n - i - 1) * sizeof t->t[0]);
            t->n--;
            t->cur = -1;
        }
        return 0;
    }
    case TTM_NEWTOOLRECTA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i >= 0)
            t->t[i].r = ti->rect;
        return 0;
    }
    case TTM_UPDATETIPTEXTA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i >= 0)
            set_tool_text(&t->t[i], ti->hinst, ti->lpszText);
        return 0;
    }
    case TTM_GETTEXTA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i >= 0 && ti->lpszText && tool_text(h, t, i))
            strncpy_(ti->lpszText, t->text, 80);
        else if (ti && ti->lpszText)
            ti->lpszText[0] = 0;
        return 0;
    }
    case TTM_GETTOOLINFOA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i < 0)
            return FALSE;
        ti->uFlags = t->t[i].flags;
        ti->rect = t->t[i].r;
        ti->hinst = t->t[i].inst;
        return TRUE;
    }
    case TTM_SETTOOLINFOA: {
        TOOLINFOA *ti = (TOOLINFOA *)lp;
        int i = ti ? find(t, ti->hwnd, ti->uId) : -1;
        if (i >= 0) {
            t->t[i].flags = ti->uFlags;
            t->t[i].r = ti->rect;
            set_tool_text(&t->t[i], ti->hinst, ti->lpszText);
        }
        return 0;
    }
    case TTM_GETTOOLCOUNT:
        return t->n;
    case TTM_RELAYEVENT:
        if (lp)
            relay(h, t, (const MSG *)lp);
        return 0;
    case TTM_SETMAXTIPWIDTH: {
        int o = t->maxw;
        t->maxw = (int)lp;
        return o;
    }
    case TTM_GETMAXTIPWIDTH:
        return t->maxw;
    case TTM_POP:
        ShowWindow(h, SW_HIDE);
        t->shown = 0;
        return 0;
    case TTM_SETDELAYTIME: case TTM_SETTIPBKCOLOR: case TTM_SETTIPTEXTCOLOR: case TTM_SETMARGIN:
    case TTM_WINDOWFROMPOINT: case TTM_TRACKACTIVATE: case TTM_TRACKPOSITION: case TTM_UPDATE:
        return 0;
    case TTM_GETCURRENTTOOLA:
        return t->shown && t->cur >= 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
