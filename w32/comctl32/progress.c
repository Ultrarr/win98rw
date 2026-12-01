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
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case PBM_SETRANGE32: {
        LRESULT o = MAKELONG(p->min, p->max);
        p->min = (int)wp;
        p->max = (int)lp;
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case PBM_GETRANGE:
        if (lp) { ((PBRANGE *)lp)->iLow = p->min; ((PBRANGE *)lp)->iHigh = p->max; }
        return wp ? p->min : p->max;
    case PBM_SETPOS: { int o = p->pos; p->pos = imax(p->min, imin(p->max, (int)wp)); InvalidateRect(h, NULL, TRUE); return o; }
    case PBM_DELTAPOS: { int o = p->pos; p->pos = imax(p->min, imin(p->max, p->pos + (int)wp)); InvalidateRect(h, NULL, TRUE); return o; }
    case PBM_SETSTEP: { int o = p->step; p->step = (int)wp; return o; }
    case PBM_STEPIT: {
        int o = p->pos;
        p->pos += p->step;
        if (p->pos > p->max)
            p->pos = p->min + (p->pos - p->max);
        InvalidateRect(h, NULL, TRUE);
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
    int held;           /* 0 none, 1 up, -1 down */
    UDACCEL acc[8];
    int nacc;
};

#define TIMER_UD 1

static int ud_horz(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & UDS_HORZ) != 0; }

static void ud_show(HWND h, struct ud *u)
{
    if (u->buddy && (GetWindowLongA(h, GWL_STYLE) & UDS_SETBUDDYINT)) {
        char t[16];
        if (u->base == 16)
            snprintf_(t, sizeof t, "0x%04X", u->pos);
        else
            snprintf_(t, sizeof t, "%d", u->pos);
        SetWindowTextA(u->buddy, t);
    }
}

static void ud_read_buddy(HWND h, struct ud *u)
{
    if (!u->buddy || !(GetWindowLongA(h, GWL_STYLE) & UDS_SETBUDDYINT))
        return;
    char t[32];
    GetWindowTextA(u->buddy, t, sizeof t);
    int v = 0, neg = 0, any = 0;
    const char *p = t;
    if (*p == '-') { neg = 1; p++; }
    for (; *p; p++) {
        if (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); any = 1; }
        else if (*p != ',' && *p != ' ' && *p != '.') break;
    }
    if (any)
        u->pos = neg ? -v : v;
}

static void ud_step(HWND h, struct ud *u, int dir)
{
    ud_read_buddy(h, u);
    int lo = imin(u->min, u->max), hi = imax(u->min, u->max);
    int delta = (u->max >= u->min ? dir : -dir) * (u->nacc ? (int)u->acc[0].nInc : 1);
    NMUPDOWN nm;
    memset(&nm, 0, sizeof nm);
    nm.iPos = u->pos;
    nm.iDelta = delta;
    if (cc_notify(h, UDN_DELTAPOS, &nm.hdr))
        return;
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
}

static void ud_attach(HWND h, struct ud *u)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (!u->buddy || !(st & (UDS_ALIGNRIGHT | UDS_ALIGNLEFT)))
        return;
    RECT b;
    GetWindowRect(u->buddy, &b);
    MapWindowPoints(NULL, GetParent(h), (POINT *)&b, 2);
    int w = 16;
    if (st & UDS_ALIGNRIGHT) {
        SetWindowPos(u->buddy, NULL, b.left, b.top, b.right - b.left - w + 2, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, NULL, b.right - w, b.top, w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(u->buddy, NULL, b.left + w - 2, b.top, b.right - b.left - w + 2, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, NULL, b.left, b.top, w, b.bottom - b.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

LRESULT WINAPI updown_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct ud *u = DATA(h);
    if (!u && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        u = mem_alloc(sizeof *u);
        if (!u)
            return FALSE;
        SET_DATA(h, u);
        u->min = 100;           /* the documented default range: 100 down to 0 */
        u->max = 0;
        u->base = 10;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        if (GetWindowLongA(h, GWL_STYLE) & UDS_AUTOBUDDY) {
            HWND prev = GetWindow(h, GW_HWNDPREV);
            if (prev) {
                u->buddy = prev;
                ud_attach(h, u);
            }
        }
        return 0;
    case WM_NCDESTROY:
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
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        if (u->buddy)
            SetFocus(u->buddy);
        ud_step(h, u, u->held);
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
            u->held = 0;
            KillTimer(h, TIMER_UD);
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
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
    case UDM_SETPOS: {
        int o = u->pos;
        u->pos = (short)LOWORD(lp);
        ud_show(h, u);
        return o;
    }
    case UDM_GETPOS:
        ud_read_buddy(h, u);
        return MAKELONG(u->pos, 0);
    case UDM_SETBUDDY: {
        HWND o = u->buddy;
        u->buddy = (HWND)wp;
        ud_attach(h, u);
        return (LRESULT)o;
    }
    case UDM_GETBUDDY:
        return (LRESULT)u->buddy;
    case UDM_SETBASE: {
        int o = u->base;
        if (wp == 10 || wp == 16)
            u->base = (int)wp;
        return o;
    }
    case UDM_GETBASE:
        return u->base;
    case UDM_SETACCEL:
        u->nacc = imin((int)wp, 8);
        if (lp)
            memcpy(u->acc, (void *)lp, (unsigned)u->nacc * sizeof(UDACCEL));
        return TRUE;
    case UDM_GETACCEL:
        if (lp)
            memcpy((void *)lp, u->acc, (unsigned)imin((int)wp, u->nacc) * sizeof(UDACCEL));
        return u->nacc;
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
        k->vk = LOBYTE(LOWORD(wp));
        k->mods = HIBYTE(LOWORD(wp));
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case HKM_GETHOTKEY:
        return MAKEWORD(k->vk, k->mods);
    case HKM_SETRULES:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
