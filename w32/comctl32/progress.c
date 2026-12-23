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

/* A new position is drawn at once; the background is erased only when the
 * bar got shorter. */
static void pb_move(HWND h, struct pb *p, int pos)
{
    pos = imax(p->min, imin(p->max, pos));
    if (pos == p->pos)
        return;
    int shrink = pos < p->pos;
    p->pos = pos;
    InvalidateRect(h, NULL, shrink);
    UpdateWindow(h);
    cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
}

/* A new range repaints later, or at once if the position had to move. */
static void pb_range(HWND h, struct pb *p)
{
    int pos = p->max >= p->min ? imax(p->min, imin(p->max, p->pos)) : p->min;
    if (pos != p->pos) {
        p->pos = pos;
        InvalidateRect(h, NULL, TRUE);
        UpdateWindow(h);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
    } else
        InvalidateRect(h, NULL, TRUE);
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
        DrawEdge(dc, &r, BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
        HBRUSH bk = p->bk == CLR_DEFAULT ? GetSysColorBrush(COLOR_3DFACE) : CreateSolidBrush(p->bk);
        HBRUSH bar = p->bar == CLR_DEFAULT ? GetSysColorBrush(COLOR_HIGHLIGHT) : CreateSolidBrush(p->bar);
        FillRect(dc, &r, bk);
        int vertical = (GetWindowLongA(h, GWL_STYLE) & PBS_VERTICAL) != 0;
        int len = vertical ? r.bottom - r.top : r.right - r.left;
        int fill = p->max > p->min ? (int)((long long)(p->pos - p->min) * len / (p->max - p->min)) : 0;
        RECT f = r;
        if (vertical)
            f.top = f.bottom - fill;
        else
            f.right = f.left + fill;
        if (GetWindowLongA(h, GWL_STYLE) & PBS_SMOOTH) {
            FillRect(dc, &f, bar);
        } else {
            /* blocks */
            int bw = imax(2, ((vertical ? r.right - r.left : r.bottom - r.top) * 2) / 3);
            for (int k = 0; k < fill; k += bw + 2) {
                RECT b = f;
                if (vertical) { b.bottom = f.bottom - k; b.top = imax(f.top, b.bottom - bw); }
                else { b.left = f.left + k; b.right = imin(f.right, b.left + bw); }
                FillRect(dc, &b, bar);
            }
        }
        if (p->bk != CLR_DEFAULT) DeleteObject(bk);
        if (p->bar != CLR_DEFAULT) DeleteObject(bar);
        EndPaint(h, &ps);
        return 0;
    }
    case PBM_SETRANGE: {
        LRESULT o = MAKELONG(p->min, p->max);
        p->min = LOWORD(lp);
        p->max = HIWORD(lp);
        pb_range(h, p);
        return o;
    }
    case PBM_SETRANGE32: {
        LRESULT o = MAKELONG(p->min, p->max);
        p->min = (int)wp;
        p->max = (int)lp;
        pb_range(h, p);
        return o;
    }
    case PBM_GETRANGE:
        if (lp) { ((PBRANGE *)lp)->iLow = p->min; ((PBRANGE *)lp)->iHigh = p->max; }
        return wp ? p->min : p->max;
    case PBM_SETPOS: { int o = p->pos; pb_move(h, p, (int)wp); return o; }
    case PBM_DELTAPOS: { int o = p->pos; pb_move(h, p, p->pos + (int)wp); return o; }
    case PBM_SETSTEP: { int o = p->step; p->step = (int)wp; return o; }
    case PBM_STEPIT: {
        /* Past either end the position wraps round inside the range. */
        int o = p->pos, n = p->pos + p->step, span = p->max - p->min;
        if (span) {
            if (n > p->max)
                n = (n - p->min) % span + p->min;
            if (n < p->min)
                n = (n - p->min) % span + p->max;
        } else
            n = p->min;
        pb_move(h, p, n);
        return o;
    }
    case PBM_GETPOS: return p->pos;
    case PBM_SETBARCOLOR: { COLORREF o = p->bar; p->bar = (COLORREF)lp; InvalidateRect(h, NULL, TRUE); return o; }
    case PBM_SETBKCOLOR: { COLORREF o = p->bk; p->bk = (COLORREF)lp; InvalidateRect(h, NULL, TRUE); return o; }
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* ------------------------------------------------------------ up-down */

struct ud {
    int min, max, pos, base;
    HWND buddy;
    WNDPROC buddy_proc;  /* the buddy's own procedure while we subclass it */
    int bint;           /* UDS_SETBUDDYINT as created (later changes ignored) */
    int keys;           /* UDS_ARROWKEYS as created */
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

static int ud_horz(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & UDS_HORZ) != 0; }
static int ud_lo(struct ud *u) { return imin(u->min, u->max); }
static int ud_hi(struct ud *u) { return imax(u->min, u->max); }
static int ud_clamp(struct ud *u, int v) { return imax(ud_lo(u), imin(ud_hi(u), v)); }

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
    int k = 0, grp = !(GetWindowLongA(h, GWL_STYLE) & UDS_NOTHOUSANDS);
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

/* Writes the position into the buddy, only when its text differs. */
static void ud_show(HWND h, struct ud *u)
{
    if (!u->buddy || !u->bint || !IsWindow(u->buddy))
        return;
    char t[24], cur[32];
    ud_format(h, u, t, sizeof t);
    GetWindowTextA(u->buddy, cur, sizeof cur);
    if (lstrcmpA(cur, t))
        SetWindowTextA(u->buddy, t);
}

/* Reads the buddy's number; FALSE when it does not hold one. */
static BOOL ud_read_buddy(struct ud *u)
{
    if (!u->buddy || !u->bint || !IsWindow(u->buddy))
        return FALSE;
    char t[32];
    GetWindowTextA(u->buddy, t, sizeof t);
    const char *p = t;
    while (*p == ' ')
        p++;
    int neg = 0, any = 0;
    long long v = 0;
    if (*p == '-') { neg = 1; p++; }
    if (u->base == 16) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
            p += 2;
        for (; *p; p++) {
            int c = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10
                  : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
            if (c < 0)
                break;
            v = v * 16 + c;
            any = 1;
        }
    } else {
        for (; *p; p++) {
            if (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); any = 1; }
            else if (*p != ',') break;
            if (v > 0x7fffffff) return FALSE;
        }
    }
    while (*p == ' ')
        p++;
    if (!any || *p)
        return FALSE;
    u->pos = (int)(neg ? -v : v);
    return TRUE;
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
    ud_read_buddy(u);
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
        if (GetWindowLongA(h, GWL_STYLE) & UDS_WRAP)
            v = v < lo ? hi : lo;
        else
            v = imax(lo, imin(hi, v));
    }
    u->pos = v;
    ud_show(h, u);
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
        if (DATA(h) == u)
            ud_step(h, u, dir);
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

/* UDS_ALIGNRIGHT/LEFT: the buddy gives up room for the arrows, which sit
 * beside it at its height. */
static void ud_attach(HWND h, struct ud *u)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (!u->buddy || !(st & (UDS_ALIGNRIGHT | UDS_ALIGNLEFT)))
        return;
    RECT b, me;
    GetWindowRect(u->buddy, &b);
    GetWindowRect(h, &me);
    MapWindowPoints(NULL, GetParent(h), (POINT *)&b, 2);
    int w = me.right - me.left;
    if (w <= 0)
        w = UD_WIDTH;
    if (st & UDS_ALIGNRIGHT) {
        SetWindowPos(u->buddy, NULL, b.left, b.top, b.right - b.left - w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, NULL, b.right - w, b.top, w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(u->buddy, NULL, b.left + w, b.top, b.right - b.left - w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, NULL, b.left, b.top, w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static HWND ud_set_buddy(HWND h, struct ud *u, HWND b)
{
    HWND o = u->buddy;
    ud_unhook(u);
    u->buddy = b && IsWindow(b) ? b : NULL;
    if (!u->buddy)
        return o;
    if (u->keys && !GetPropA(b, ud_prop)) {
        SetPropA(b, ud_prop, h);
        u->buddy_proc = (WNDPROC)SetWindowLongA(b, GWL_WNDPROC, (LONG)ud_buddy_proc);
    }
    ud_attach(h, u);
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
        return DefWindowProcA(h, m, wp, lp);
    }
    case WM_CREATE: {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        u->unicode = cc_notifyformat(h);
        /* A vertical control is always the standard width; a horizontal one
         * no taller than that. */
        if (!(cs->style & UDS_HORZ) && cs->cx != UD_WIDTH)
            SetWindowPos(h, NULL, 0, 0, UD_WIDTH, cs->cy, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
        else if ((cs->style & UDS_HORZ) && cs->cy > UD_WIDTH)
            SetWindowPos(h, NULL, 0, 0, cs->cx, UD_WIDTH, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
        if (cs->style & UDS_AUTOBUDDY) {
            HWND prev = GetWindow(h, GW_HWNDPREV);
            if (prev)
                ud_set_buddy(h, u, prev);
        }
        return 0;
    }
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
        if (u->buddy)
            SetFocus(u->buddy);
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
            ud_step(h, u, u->held);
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
        int o = u->pos;
        int v = m == UDM_SETPOS ? (short)LOWORD(lp) : (int)lp;
        if (u->bint)
            ud_read_buddy(u), o = u->pos;
        u->pos = ud_clamp(u, v);
        ud_show(h, u);
        cc_event(EVENT_OBJECT_VALUECHANGE, h, 0);
        return m == UDM_SETPOS ? (LRESULT)(WORD)o : o;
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
        ud_read_buddy(u);
        u->base = (int)wp;
        ud_show(h, u);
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
    case UDM_SETUNICODEFORMAT: {
        BOOL o = u->unicode;
        u->unicode = wp != 0;
        return o;
    }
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
