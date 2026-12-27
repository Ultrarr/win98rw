/* COMCTL32.DLL for win98rw: the progress bar (msctls_progress32), the
 * up-down control (msctls_updown32) and the hot key control
 * (msctls_hotkey32).
 *
 * The up-down control can own a buddy window (UDS_SETBUDDYINT writes the
 * position into it as text, UDS_ALIGNRIGHT/LEFT sits beside it) and sends
 * UDN_DELTAPOS, then WM_VSCROLL/WM_HSCROLL SB_THUMBPOSITION, while an
 * arrow is held (auto repeat). The hot key control shows the key typed
 * with its modifiers ("Ctrl + Alt + K").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

/* -------------------------------------------------------- progress bar */

struct pb { int min, max, pos, step; COLORREF bar, bk; };

/* the lower end first: a range turned upside down leaves only its two ends */
static int pb_clamp(struct pb *p, int v) { return v < p->min ? p->min : v > p->max ? p->max : v; }

/* A new position is drawn at once; the background is erased only when the
 * bar got shorter or began again. */
static void pb_move(HWND h, struct pb *p, int pos, int again)
{
    if (pos == p->pos)
        return;
    int shrink = pos < p->pos || again;
    p->pos = pos;
    InvalidateRect(h, NULL, shrink);
    UpdateWindow(h);
    cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
}

/* A new range repaints later, or at once if the position had to move. */
static void pb_range(HWND h, struct pb *p, int min, int max)
{
    if (min == p->min && max == p->max)
        return;
    int was = p->pos;
    p->min = min;
    p->max = max;
    p->pos = pb_clamp(p, was);
    InvalidateRect(h, NULL, TRUE);
    if (p->pos != was) {
        UpdateWindow(h);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
    }
}

LRESULT WINAPI progress_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct pb *p = DATA(h);
    if (!p && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        p = mem_alloc(sizeof *p);
        if (!p)
            return FALSE;
        SET_DATA(h, p);
        p->max = 100;
        p->step = 10;
        p->bar = p->bk = CLR_DEFAULT;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        /* it has a frame of its own instead of the one asked for */
        SetWindowLongA(h, GWL_EXSTYLE, (GetWindowLongA(h, GWL_EXSTYLE) & ~(LONG)WS_EX_CLIENTEDGE) | WS_EX_STATICEDGE);
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    case WM_NCDESTROY:
        mem_free(p);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        cc_fill(dc, &r, cc_color(p->bk, COLOR_3DFACE));
        HBRUSH bar = CreateSolidBrush(cc_color(p->bar, COLOR_HIGHLIGHT));
        InflateRect(&r, -1, -1);
        /* Blocks two thirds as long as the bar is wide: as many whole ones as
         * the length needs. The pixel at the far end is never reached. */
        int vertical = (cc_style(h) & PBS_VERTICAL) != 0;
        int len = vertical ? r.bottom - r.top : r.right - r.left, wide = vertical ? r.right - r.left : r.bottom - r.top;
        long long part = (long long)p->max - p->min;
        int fill = part > 0 ? (int)((((long long)imin(p->pos, p->max) - p->min) * len + part / 2) / part) : 0;
        int block = imax(1, wide * 2 / 3), step = block + 2;
        if (cc_style(h) & PBS_SMOOTH)
            block = step = imax(1, fill);
        for (int k = 0; k < fill; k += step) {
            int end = imin(k + block, len - 1);
            RECT b = r;
            if (vertical) { b.top = r.bottom - end; b.bottom = r.bottom - k; }
            else { b.left = r.left + k; b.right = r.left + end; }
            if (end > k)
                FillRect(dc, &b, bar);
        }
        DeleteObject(bar);
        EndPaint(h, &ps);
        return 0;
    }
    case PBM_SETRANGE: case PBM_SETRANGE32: {
        LRESULT o = MAKELONG(p->min, p->max);
        if (m == PBM_SETRANGE)
            pb_range(h, p, LOWORD(lp), HIWORD(lp));
        else
            pb_range(h, p, (int)wp, (int)lp);
        return o;
    }
    case PBM_GETRANGE:
        if (lp) { ((PBRANGE *)lp)->iLow = p->min; ((PBRANGE *)lp)->iHigh = p->max; }
        return wp ? p->min : p->max;
    case PBM_SETPOS: { int o = p->pos; pb_move(h, p, pb_clamp(p, (int)wp), 0); return o; }
    case PBM_DELTAPOS: { int o = p->pos; pb_move(h, p, pb_clamp(p, p->pos + (int)wp), 0); return o; }
    case PBM_SETSTEP: return cc_swap(p->step, (int)wp);
    case PBM_STEPIT: {
        /* Past either end the position wraps round inside the range. */
        int o = p->pos, n = p->pos + p->step, span = p->max - p->min, again = n > p->max || n < p->min;
        if (span) {
            if (n > p->max)
                n = (n - p->min) % span + p->min;
            if (n < p->min)
                n = (n - p->min) % span + p->max;
        } else
            n = p->min;
        pb_move(h, p, n, again);
        return o;
    }
    case PBM_GETPOS: return p->pos;
    case PBM_SETBARCOLOR: InvalidateRect(h, NULL, TRUE); return cc_swap(p->bar, (COLORREF)lp);
    case PBM_SETBKCOLOR: InvalidateRect(h, NULL, TRUE); return cc_swap(p->bk, (COLORREF)lp);
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* ------------------------------------------------------------ up-down */

struct ud {
    int min, max, pos, base;
    HWND buddy;
    enum { OTHER, EDIT, LIST } kind;    /* of the buddy, by the name of its class */
    WNDPROC buddy_proc;  /* the buddy's own procedure while we subclass it */
    int bint;           /* UDS_SETBUDDYINT as created (later changes ignored) */
    int shown;          /* the position was written into a buddy once */
    int keys;           /* UDS_ARROWKEYS as created */
    int horz;           /* UDS_HORZ as created: a style changed later turns nothing */
    int held;           /* 0 none, 1 up, -1 down */
    int key;            /* the same, for the buddy's keys */
    DWORD held_since;   /* GetTickCount when the arrow went down */
    UDACCEL acc[8];
    int nacc;
    BOOL unicode;
};

#define TIMER_UD 1
#define UD_WIDTH 16
static const char ud_prop[] = "W98RW_UpDown";

static int ud_horz(HWND h) { return ((struct ud *)DATA(h))->horz; }
static int ud_lo(struct ud *u) { return imin(u->min, u->max); }
static int ud_hi(struct ud *u) { return imax(u->min, u->max); }

/* hexadecimal numbers have no sign, those of the range as little */
static int ud_clamp(struct ud *u, int v)
{
    if (u->base != 16)
        return imax(ud_lo(u), imin(ud_hi(u), v));
    unsigned a = (unsigned)u->min, b = (unsigned)u->max, lo = a < b ? a : b, hi = a < b ? b : a;
    return (int)((unsigned)v < lo ? lo : (unsigned)v > hi ? hi : (unsigned)v);
}

/* The position as the buddy shows it: decimal with thousands separators
 * (unless UDS_NOTHOUSANDS), or 0x-prefixed hex. */
static void ud_format(HWND h, struct ud *u, char *t, int n)
{
    if (u->base == 16) {
        snprintf_(t, (unsigned)n, "0x%04X", (unsigned)u->pos);
        return;
    }
    char d[16];
    unsigned v = u->pos < 0 ? 0u - (unsigned)u->pos : (unsigned)u->pos;
    int k = 0, grp = !(cc_style(h) & UDS_NOTHOUSANDS);
    do {
        if (grp && k && k % 4 == 3)
            d[k++] = ',';
        d[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    int o = 0;
    if (u->pos < 0 && o < n - 1)
        t[o++] = '-';
    while (k && o < n - 1)
        t[o++] = d[--k];
    t[o] = 0;
}

static int ud_told(struct ud *u) { return u->buddy && u->bint && IsWindow(u->buddy); }

/* A number as the buddy may hold it, FALSE for anything else. No digits are
 * 0, thousands separators may be anywhere and more than 32 bits are lost. */
static BOOL ud_parse(struct ud *u, const char *t, int *to)
{
    int hex = u->base == 16, neg = 0;
    unsigned v = 0;
    if (hex && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
        t += 2;
    else if (!hex && *t == '-')
        neg = 1, t++;
    for (; *t; t++) {
        if (!hex && *t == ',')
            continue;
        int c = hexval(*t);
        if (c < 0 || c >= u->base)
            return FALSE;
        v = v * (unsigned)u->base + (unsigned)c;
    }
    *to = (int)(neg ? 0u - v : v);
    return TRUE;
}

/* Takes the position from the buddy, a list box's is the item chosen there:
 * FALSE when that holds no number or one outside the range, which becomes the
 * end of the range next to it. */
static BOOL ud_read_buddy(struct ud *u)
{
    if (!ud_told(u))
        return FALSE;
    char t[32] = "";
    int v;
    if (u->kind == LIST) {
        v = (int)SendMessageA(u->buddy, LB_GETCURSEL, 0, 0);
    } else {
        GetWindowTextA(u->buddy, t, sizeof t);
        if (!ud_parse(u, t, &v))
            return FALSE;
    }
    u->pos = ud_clamp(u, v);
    return u->pos == v;
}

/* Writes the position into the buddy. */
static void ud_write(HWND h, struct ud *u)
{
    char t[24];
    if (!ud_told(u))
        return;
    u->shown = 1;
    if (u->kind == LIST) {
        SendMessageA(u->buddy, LB_SETCURSEL, (WPARAM)u->pos, 0);
        return;
    }
    ud_format(h, u, t, sizeof t);
    SetWindowTextA(u->buddy, t);
}

/* A new position; the buddy keeps its text if that is the same number. */
static void ud_put(HWND h, struct ud *u, int v)
{
    BOOL same = u->shown && ud_read_buddy(u) && u->pos == v;
    u->pos = v;
    if (!same)
        ud_write(h, u);
}

/* The increment after the arrow has been held for a while (UDM_SETACCEL). */
static int ud_inc(struct ud *u)
{
    if (!u->nacc)
        return 1;
    DWORD secs = u->held ? (GetTickCount() - u->held_since) / 1000 : 0;
    int inc = (int)u->acc[0].nInc;
    for (int i = 0; i < u->nacc; i++)
        if (secs >= u->acc[i].nSec)
            inc = (int)u->acc[i].nInc;
    return inc ? inc : 1;
}

/* WinEvent: an arrow goes down or comes up */
static void ud_arrow(HWND h, int dir) { cc_event(EVENT_OBJECT_STATECHANGE, h, dir > 0 ? 1 : 2); }

static void ud_step(HWND h, struct ud *u, int dir)
{
    int delta = (u->max >= u->min ? dir : -dir) * ud_inc(u);
    NMUPDOWN nm;
    memset(&nm, 0, sizeof nm);
    nm.iPos = u->pos;
    nm.iDelta = delta;
    if (cc_notify(h, UDN_DELTAPOS, &nm.hdr))
        return;
    int lo = ud_lo(u), hi = ud_hi(u);
    int v = u->pos + nm.iDelta;
    if (v < lo || v > hi) {
        if (cc_style(h) & UDS_WRAP)
            v = v < lo ? hi : lo;
        else
            v = imax(lo, imin(hi, v));
    }
    ud_put(h, u, v);
    if (DATA(h) != u)
        return;
    SendMessageA(GetParent(h), ud_horz(h) ? WM_HSCROLL : WM_VSCROLL, MAKEWPARAM(SB_THUMBPOSITION, v), (LPARAM)h);
    if (DATA(h) == u)
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
}

/* UDS_ARROWKEYS: the buddy's up and down keys move the position. */
static LRESULT WINAPI ud_buddy_proc(HWND b, UINT m, WPARAM wp, LPARAM lp)
{
    HWND h = (HWND)GetPropA(b, ud_prop);
    struct ud *u = h ? DATA(h) : NULL;
    if (!u || !u->buddy_proc)
        return DefWindowProcA(b, m, wp, lp);
    WNDPROC old = u->buddy_proc;
    if (m == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN) && IsWindowEnabled(h)) {
        int dir = wp == VK_UP ? 1 : -1;
        if (u->key != dir) {
            u->key = dir;
            ud_arrow(h, dir);
        }
        if (DATA(h) == u) {
            ud_read_buddy(u);
            ud_step(h, u, dir);
        }
        return 0;
    }
    if (m == WM_KEYUP && (wp == VK_UP || wp == VK_DOWN) && u->key) {
        int dir = u->key;
        u->key = 0;
        ud_arrow(h, dir);
        return 0;
    }
    if (m == WM_NCDESTROY) {
        SetWindowLongA(b, GWL_WNDPROC, (LONG)old);
        RemovePropA(b, ud_prop);
        u->buddy_proc = NULL;
        u->buddy = NULL;
    }
    return CallWindowProcA(old, b, m, wp, lp);
}

static void ud_unhook(struct ud *u)
{
    if (u->buddy_proc && IsWindow(u->buddy)) {
        if (GetWindowLongA(u->buddy, GWL_WNDPROC) == (LONG)ud_buddy_proc)
            SetWindowLongA(u->buddy, GWL_WNDPROC, (LONG)u->buddy_proc);
        RemovePropA(u->buddy, ud_prop);
    }
    u->buddy_proc = NULL;
}

/* Beside the buddy (UDS_ALIGNRIGHT/LEFT) the control loses its border for
 * good and has the buddy's height; the buddy gives up room for it, each time
 * it is asked to. One with both kinds of border is overlapped by 2 pixels.
 * Alone a vertical control is always the standard width. */
static void ud_place(HWND h, struct ud *u)
{
    const UINT how = SWP_NOZORDER | SWP_NOACTIVATE;
    DWORD st = cc_style(h);
    RECT me;
    if (!u->buddy || !(st & (UDS_ALIGNRIGHT | UDS_ALIGNLEFT))) {
        GetWindowRect(h, &me);
        MapWindowPoints(NULL, GetParent(h), (POINT *)&me, 2);
        int w = u->horz ? me.right - me.left : UD_WIDTH + (st & WS_BORDER ? 2 * GetSystemMetrics(SM_CXBORDER) : 0);
        SetWindowPos(h, NULL, me.left, me.top, w, me.bottom - me.top, how | SWP_FRAMECHANGED);
        return;
    }
    RECT b;
    int room = UD_WIDTH - 1, right = (st & UDS_ALIGNRIGHT) != 0;
    int both = (cc_style(u->buddy) & WS_BORDER) && (GetWindowLongA(u->buddy, GWL_EXSTYLE) & WS_EX_CLIENTEDGE);
    SetWindowLongA(h, GWL_STYLE, (LONG)(st & ~(DWORD)WS_BORDER));
    SetWindowLongA(h, GWL_EXSTYLE, GetWindowLongA(h, GWL_EXSTYLE) & ~(LONG)WS_EX_CLIENTEDGE);
    GetWindowRect(u->buddy, &b);
    MapWindowPoints(NULL, GetParent(h), (POINT *)&b, 2);
    int w = room + (both ? 2 : 0), ht = b.bottom - b.top;
    SetWindowPos(u->buddy, NULL, right ? b.left : b.left + room, b.top, b.right - b.left - room, ht, how);
    if (DATA(h) == u)
        SetWindowPos(h, NULL, right ? b.right - w : b.left, b.top, w, ht, how | SWP_FRAMECHANGED);
}

static HWND ud_set_buddy(HWND h, struct ud *u, HWND b)
{
    HWND o = u->buddy;
    if (!b && (cc_style(h) & UDS_AUTOBUDDY))
        b = GetWindow(h, GW_HWNDPREV);
    ud_unhook(u);
    u->buddy = b && IsWindow(b) ? b : NULL;
    char cls[12] = "";
    if (u->buddy)
        GetClassNameA(b, cls, sizeof cls);
    u->kind = !lstrcmpiA(cls, "Edit") ? EDIT : !lstrcmpiA(cls, "ListBox") ? LIST : OTHER;
    if (u->buddy && u->keys && !GetPropA(b, ud_prop)) {
        SetPropA(b, ud_prop, h);
        u->buddy_proc = (WNDPROC)SetWindowLongA(b, GWL_WNDPROC, (LONG)ud_buddy_proc);
    }
    ud_place(h, u);
    return o;
}

LRESULT WINAPI updown_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct ud *u = DATA(h);
    if (!u && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE: {
        u = mem_alloc(sizeof *u);
        if (!u)
            return FALSE;
        SET_DATA(h, u);
        u->min = 100;           /* the documented default range: 100 down to 0 */
        u->max = 0;
        u->base = 10;
        static const UDACCEL def[3] = { { 0, 1 }, { 2, 5 }, { 5, 20 } };
        memcpy(u->acc, def, sizeof def);
        u->nacc = 3;
        DWORD st = ((CREATESTRUCTA *)lp)->style;
        u->bint = (st & UDS_SETBUDDYINT) != 0;
        u->keys = (st & UDS_ARROWKEYS) != 0;
        u->horz = (st & UDS_HORZ) != 0;
        return DefWindowProcA(h, m, wp, lp);
    }
    case WM_CREATE:
        u->unicode = cc_created(h, cc_parent(h));
        ud_set_buddy(h, u, NULL);       /* the window before it with UDS_AUTOBUDDY */
        if (DATA(h) == u)
            ud_write(h, u);
        return 0;
    case WM_DESTROY:
        ud_unhook(u);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        ud_unhook(u);
        mem_free(u);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_ERASEBKGND:
        return 1;
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        RECT a = r, b = r;
        int en = IsWindowEnabled(h);
        if (ud_horz(h)) {
            a.right = b.left = (r.left + r.right) / 2;
            DrawFrameControl(dc, &a, DFC_SCROLL, DFCS_SCROLLLEFT | (u->held == -1 ? DFCS_PUSHED : 0) | (en ? 0 : DFCS_INACTIVE));
            DrawFrameControl(dc, &b, DFC_SCROLL, DFCS_SCROLLRIGHT | (u->held == 1 ? DFCS_PUSHED : 0) | (en ? 0 : DFCS_INACTIVE));
        } else {
            a.bottom = b.top = (r.top + r.bottom) / 2;
            DrawFrameControl(dc, &a, DFC_SCROLL, DFCS_SCROLLUP | (u->held == 1 ? DFCS_PUSHED : 0) | (en ? 0 : DFCS_INACTIVE));
            DrawFrameControl(dc, &b, DFC_SCROLL, DFCS_SCROLLDOWN | (u->held == -1 ? DFCS_PUSHED : 0) | (en ? 0 : DFCS_INACTIVE));
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        RECT r;
        GetClientRect(h, &r);
        int up = ud_horz(h) ? GET_X_LPARAM_(lp) >= r.right / 2 : GET_Y_LPARAM_(lp) < r.bottom / 2;
        u->held = up ? 1 : -1;
        u->held_since = GetTickCount();
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        if (u->buddy && u->kind != OTHER)
            SetFocus(u->buddy);
        ud_read_buddy(u);
        ud_arrow(h, up ? 1 : -1);
        if (DATA(h) != u || !u->held)
            return 0;
        ud_step(h, u, u->held);
        if (DATA(h) != u || !u->held)
            return 0;
        SetTimer(h, TIMER_UD, 400, NULL);
        return 0;
    }
    case WM_TIMER:
        if (u->held) {
            ud_read_buddy(u);
            ud_step(h, u, u->held);
            if (DATA(h) != u || !u->held)
                return 0;
            SetTimer(h, TIMER_UD, 80, NULL);
        }
        return 0;
    case WM_LBUTTONUP:
        if (u->held) {
            int dir = u->held;
            u->held = 0;
            KillTimer(h, TIMER_UD);
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            ud_arrow(h, dir);
            if (DATA(h) != u)
                return 0;
            SendMessageA(GetParent(h), ud_horz(h) ? WM_HSCROLL : WM_VSCROLL, MAKEWPARAM(SB_ENDSCROLL, u->pos), (LPARAM)h);
        }
        return 0;
    case UDM_SETRANGE:
        u->max = (short)LOWORD(lp);
        u->min = (short)HIWORD(lp);
        return 0;
    case UDM_SETRANGE32:
        u->min = (int)wp;
        u->max = (int)lp;
        return 0;
    case UDM_GETRANGE:
        return MAKELONG(u->max, u->min);
    case UDM_GETRANGE32:
        if (wp) *(int *)wp = u->min;
        if (lp) *(int *)lp = u->max;
        return 0;
    case UDM_SETPOS:
    case UDM_SETPOS32: {
        int o = u->pos;         /* not what the buddy holds by now */
        ud_put(h, u, ud_clamp(u, m == UDM_SETPOS ? (short)LOWORD(lp) : (int)lp));
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        return o;
    }
    case UDM_GETPOS: {
        BOOL ok = ud_read_buddy(u);
        return MAKELONG(u->pos, !ok);
    }
    case UDM_GETPOS32: {
        BOOL ok = ud_read_buddy(u);
        if (lp)
            *(BOOL *)lp = !ok;
        return u->pos;
    }
    case UDM_SETBUDDY:
        return (LRESULT)ud_set_buddy(h, u, (HWND)wp);
    case UDM_GETBUDDY:
        return (LRESULT)u->buddy;
    case UDM_SETBASE: {
        if (wp != 10 && wp != 16)
            return 0;
        int o = u->base;
        BOOL good = u->shown && ud_read_buddy(u);
        u->base = (int)wp;
        if (!good || o != u->base)
            ud_write(h, u);
        return o;
    }
    case UDM_GETBASE:
        return u->base;
    case UDM_SETACCEL:
        if (!wp || !lp)
            return FALSE;
        u->nacc = imin((int)wp, 8);
        memcpy(u->acc, (void *)lp, (unsigned)u->nacc * sizeof(UDACCEL));
        return TRUE;
    case UDM_GETACCEL:
        if (lp)
            memcpy((void *)lp, u->acc, (unsigned)imin((int)wp, u->nacc) * sizeof(UDACCEL));
        return u->nacc;
    case UDM_SETUNICODEFORMAT: return cc_swap(u->unicode, wp != 0);
    case UDM_GETUNICODEFORMAT:
        return u->unicode;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* -------------------------------------------------------------- hot key */

struct hk { WORD vk; BYTE mods; };

LRESULT WINAPI hotkey_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct hk *k = DATA(h);
    if (!k && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        k = mem_alloc(sizeof *k);
        if (!k)
            return FALSE;
        SET_DATA(h, k);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        mem_free(k);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS | DLGC_WANTARROWS;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        return 0;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (wp == VK_SHIFT || wp == VK_CONTROL || wp == VK_MENU)
            return 0;
        if ((wp == VK_BACK || wp == VK_DELETE) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            k->vk = 0;
            k->mods = 0;
        } else {
            k->vk = (WORD)wp;
            k->mods = (BYTE)(((GetKeyState(VK_SHIFT) & 0x8000) ? HOTKEYF_SHIFT : 0) |
                             ((GetKeyState(VK_CONTROL) & 0x8000) ? HOTKEYF_CONTROL : 0) |
                             ((GetKeyState(VK_MENU) & 0x8000) ? HOTKEYF_ALT : 0));
        }
        InvalidateRect(h, NULL, TRUE);
        SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), EN_CHANGE), (LPARAM)h);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        return 0;
    case WM_CHAR: case WM_SYSCHAR:
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
        DrawEdge(dc, &r, EDGE_SUNKEN, BF_RECT | BF_ADJUST);
        char t[64] = "";
        if (k->mods & HOTKEYF_CONTROL) strncpy_(t + strlen(t), "Ctrl + ", sizeof t - strlen(t));
        if (k->mods & HOTKEYF_SHIFT) strncpy_(t + strlen(t), "Shift + ", sizeof t - strlen(t));
        if (k->mods & HOTKEYF_ALT) strncpy_(t + strlen(t), "Alt + ", sizeof t - strlen(t));
        if (k->vk) {
            char n[32];
            if (!GetKeyNameTextA((LONG)(MapVirtualKeyA(k->vk, 0) << 16), n, sizeof n))
                snprintf_(n, sizeof n, "#%d", k->vk);
            strncpy_(t + strlen(t), n, sizeof t - strlen(t));
        } else {
            strncpy_(t, "None", sizeof t);
        }
        HGDIOBJ o = SelectObject(dc, cc_font());
        r.left += 2;
        cc_text(dc, t, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, 0);
        SelectObject(dc, o);
        EndPaint(h, &ps);
        return 0;
    }
    case HKM_SETHOTKEY:
        if (k->vk == LOBYTE(LOWORD(wp)) && k->mods == HIBYTE(LOWORD(wp)))
            return 0;
        k->vk = LOBYTE(LOWORD(wp));
        k->mods = HIBYTE(LOWORD(wp));
        InvalidateRect(h, NULL, TRUE);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        return 0;
    case HKM_GETHOTKEY:
        return MAKEWORD(k->vk, k->mods);
    case HKM_SETRULES:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
