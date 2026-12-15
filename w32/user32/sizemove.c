/* USER32.DLL for win98rw: moving and sizing a window (WM_SYSCOMMAND
 * SC_MOVE and SC_SIZE), with the mouse (a press on the caption or the
 * sizing border: DefWindowProc's WM_NCLBUTTONDOWN) or the keyboard (Move
 * and Size in the system menu, Alt+Space). The window hears
 * WM_ENTERSIZEMOVE, WM_MOVING or WM_SIZING at every step (it may change
 * the rectangle), and WM_EXITSIZEMOVE at the end. With "Show window
 * contents while dragging" (SPI_GETDRAGFULLWINDOWS) the window moves at
 * every step; without, an inverted outline moves and the window moves
 * once, at the end, which costs far less on a 486. Esc or the right
 * button puts the window back where it was. docs/MOUSE.md#moving-and-sizing-windows.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define KEY_STEP 8                  /* pixels per arrow key (Ctrl: 1) */

/* SPI_GETDRAGFULLWINDOWS: -1 not read yet. W98RW_DRAGFULL (the registry
 * through it) is 1 or 0; otherwise (AUTO) full windows on a Pentium or
 * later and the outline on a 486, where repainting the windows below at
 * every step is slow */
static int drag_full = -1;

static int cpu_family(void)
{
    u32 f0, f1;
    __asm__ volatile("pushfl; popl %0; movl %0, %1; xorl $0x200000, %0; pushl %0; popfl; pushfl; popl %0; pushl %1; popfl"
                     : "=&r"(f0), "=&r"(f1));
    if (!((f0 ^ f1) & 0x200000))
        return 4;                   /* no CPUID: a 486 */
    u32 a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (int)(a >> 8 & 15);
}

int drag_full_windows(void)
{
    if (drag_full < 0) {
        char v[8] = "";
        GetEnvironmentVariableA("W98RW_DRAGFULL", v, sizeof v);
        if (v[0] == '1' || v[0] == '0')
            drag_full = v[0] == '1';
        else
            drag_full = cpu_family() >= 5;
    }
    return drag_full;
}
void set_drag_full_windows(int on) { drag_full = on != 0; }

/* the outline: the rectangle's frame, b pixels wide, inverted through a
 * half-tone brush (drawn twice it is gone) */
static HBRUSH halftone(void)
{
    static HBRUSH br;
    if (!br) {
        static const WORD bits[8] = { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
        HBITMAP bm = CreateBitmap(8, 8, 1, 1, bits);
        br = CreatePatternBrush(bm);
        DeleteObject(bm);
    }
    return br;
}

static void outline(const RECT *r, int b)
{
    HDC dc = GetDC(NULL);
    HGDIOBJ o = SelectObject(dc, halftone());
    int cx = r->right - r->left, cy = r->bottom - r->top;
    b = imin(b, imin(cx, cy) / 2);
    PatBlt(dc, r->left, r->top, cx, b, PATINVERT);
    PatBlt(dc, r->left, r->bottom - b, cx, b, PATINVERT);
    PatBlt(dc, r->left, r->top + b, b, cy - 2 * b, PATINVERT);
    PatBlt(dc, r->right - b, r->top + b, b, cy - 2 * b, PATINVERT);
    SelectObject(dc, o);
    ReleaseDC(NULL, dc);
}

/* which edges an SC_SIZE moves: WMSZ_LEFT 1 .. WMSZ_BOTTOMRIGHT 8 */
#define E_L 1
#define E_R 2
#define E_T 4
#define E_B 8
static const u8 wmsz_edges[9] = { 0, E_L, E_R, E_T, E_T | E_L, E_T | E_R, E_B, E_B | E_L, E_B | E_R };
static int edges_wmsz(int e)
{
    for (int i = 1; i < 9; i++)
        if (wmsz_edges[i] == e)
            return i;
    return 0;
}
static LPCSTR edges_cursor(int e)
{
    if (!e) return IDC_SIZEALL;
    if (e == E_L || e == E_R) return IDC_SIZEWE;
    if (e == E_T || e == E_B) return IDC_SIZENS;
    return e == (E_T | E_L) || e == (E_B | E_R) ? IDC_SIZENWSE : IDC_SIZENESW;
}

/* the pointer where an edge (or the middle) of r is */
static void edges_point(const RECT *r, int e, POINT *p)
{
    p->x = e & E_L ? r->left : e & E_R ? r->right - 1 : (r->left + r->right) / 2;
    p->y = e & E_T ? r->top : e & E_B ? r->bottom - 1 : (r->top + r->bottom) / 2;
}

HCURSOR track_cursor;               /* msg.c: the pointer while the loop runs */

void size_move(struct wnd *w, WPARAM wp, LPARAM lp)
{
    HWND h = w->h;
    int sizing = (wp & 0xFFF0) == SC_SIZE, code = (int)(wp & 15), by_mouse = code != 0;
    if (w->iconic || (w->style & WS_MAXIMIZE) || !IsWindowVisible(h))
        return;
    if (sizing && !(w->style & WS_THICKFRAME))
        return;
    int edges = sizing && code <= 8 ? wmsz_edges[code] : 0;
    if (sizing && by_mouse && !edges)
        return;
    RECT start = w->wr, r = start, shown = start;
    RECT pr = w->parent->cr;            /* the parent's client: a child stays in it */
    RECT lim = (w->style & WS_CHILD) ? pr : (RECT){ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    MINMAXINFO mm;
    memset(&mm, 0, sizeof mm);
    mm.ptMaxSize.x = GetSystemMetrics(SM_CXMAXIMIZED); mm.ptMaxSize.y = GetSystemMetrics(SM_CYMAXIMIZED);
    mm.ptMinTrackSize.x = GetSystemMetrics(SM_CXMINTRACK); mm.ptMinTrackSize.y = GetSystemMetrics(SM_CYMINTRACK);
    mm.ptMaxTrackSize.x = GetSystemMetrics(SM_CXMAXTRACK); mm.ptMaxTrackSize.y = GetSystemMetrics(SM_CYMAXTRACK);
    if (sizing)
        SendMessageA(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
    int full = drag_full_windows(), b = GetSystemMetrics(SM_CXFRAME), drawn = 0;
    POINT anchor;
    if (by_mouse && lp)
        anchor.x = (short)LOWORD(lp), anchor.y = (short)HIWORD(lp);
    else
        GetCursorPos(&anchor);
    if (!by_mouse) {
        /* the keyboard: the pointer to the caption's middle (moving) or
         * the window's (sizing, until an arrow picks an edge) */
        int border, cap;
        frame_metrics(w, &border, &cap);
        anchor.x = (r.left + r.right) / 2;
        anchor.y = sizing || !cap ? (r.top + r.bottom) / 2 : r.top + border + cap / 2;
        SetCursorPos(anchor.x, anchor.y);
    }
    struct wnd *old_cap = capture_w;
    SetCapture(h);
    track_cursor = LoadCursorA(NULL, edges_cursor(sizing ? edges : 0));
    SetCursor(track_cursor);
    SendMessageA(h, WM_ENTERSIZEMOVE, 0, 0);
    int cancel = 0, done = 0, key_pick = sizing && !by_mouse && !edges;
    POINT at = anchor;
    MSG m;
    while (!done && W(h) && capture_w == w) {
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE) && by_mouse && !(mouse_buttons_down() & 1)) {
            done = 1;                   /* let go while nobody looked */
            break;
        }
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            cancel = 1;
            break;
        }
        POINT p = at;
        int moved = 0;
        switch (m.message) {
        case WM_MOUSEMOVE: case WM_LBUTTONUP: case WM_RBUTTONDOWN:
            p.x = (short)LOWORD(m.lParam); p.y = (short)HIWORD(m.lParam);
            ClientToScreen(m.hwnd, &p);
            moved = 1;
            break;
        case WM_NCMOUSEMOVE: case WM_NCLBUTTONUP: case WM_NCRBUTTONDOWN:
            p.x = (short)LOWORD(m.lParam); p.y = (short)HIWORD(m.lParam);
            moved = 1;
            break;
        case WM_LBUTTONDOWN: case WM_NCLBUTTONDOWN: case WM_RBUTTONUP: case WM_NCRBUTTONUP:
        case WM_LBUTTONDBLCLK: case WM_NCLBUTTONDBLCLK: case WM_MOUSEWHEEL:
            break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {
            int step = GetKeyState(VK_CONTROL) & 0x8000 ? 1 : KEY_STEP, dx = 0, dy = 0;
            switch (m.wParam) {
            case VK_RETURN: done = 1; break;
            case VK_ESCAPE: cancel = done = 1; break;
            case VK_LEFT: dx = -step; break;
            case VK_RIGHT: dx = step; break;
            case VK_UP: dy = -step; break;
            case VK_DOWN: dy = step; break;
            }
            if (!dx && !dy)
                break;
            if (key_pick || (sizing && !by_mouse && (edges == E_L || edges == E_R) && dy) ||
                (sizing && !by_mouse && (edges == E_T || edges == E_B) && dx)) {
                /* the keyboard picks the edges: the first arrow one, an
                 * arrow across it the corner; the pointer goes there */
                edges |= dx < 0 ? E_L : dx > 0 ? E_R : dy < 0 ? E_T : E_B;
                key_pick = 0;
                edges_point(&r, edges, &at);
                anchor = at;
                start = r;
                SetCursorPos(at.x, at.y);
                track_cursor = LoadCursorA(NULL, edges_cursor(edges));
                SetCursor(track_cursor);
                break;
            }
            p.x = at.x + dx; p.y = at.y + dy;
            SetCursorPos(p.x, p.y);
            moved = 1;
            break;
        }
        case WM_KEYUP: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
            break;
        case WM_PAINT:
            /* a window paints under the outline: off while it does */
            if (drawn) outline(&shown, b);
            DispatchMessageA(&m);
            if (drawn) outline(&shown, b);
            break;
        default:
            DispatchMessageA(&m);
        }
        if (m.message == WM_LBUTTONUP || m.message == WM_NCLBUTTONUP)
            done = 1;
        if (m.message == WM_RBUTTONDOWN || m.message == WM_NCRBUTTONDOWN)
            cancel = done = 1;
        if (!moved || cancel || key_pick)
            continue;
        /* a child's pointer stays in its parent */
        p.x = imax(lim.left, imin(p.x, lim.right - 1));
        p.y = imax(lim.top, imin(p.y, lim.bottom - 1));
        if (p.x == at.x && p.y == at.y && !done)
            continue;
        at = p;
        int dx = p.x - anchor.x, dy = p.y - anchor.y;
        r = start;
        if (!sizing) {
            rc_off(&r, dx, dy);
        } else {
            int minx = mm.ptMinTrackSize.x, miny = mm.ptMinTrackSize.y;
            int maxx = mm.ptMaxTrackSize.x, maxy = mm.ptMaxTrackSize.y;
            if (edges & E_L) r.left = imax(r.right - maxx, imin(r.left + dx, r.right - minx));
            if (edges & E_R) r.right = imin(r.left + maxx, imax(r.right + dx, r.left + minx));
            if (edges & E_T) r.top = imax(r.bottom - maxy, imin(r.top + dy, r.bottom - miny));
            if (edges & E_B) r.bottom = imin(r.top + maxy, imax(r.bottom + dy, r.top + miny));
        }
        if (sizing)
            SendMessageA(h, WM_SIZING, (WPARAM)edges_wmsz(edges), (LPARAM)&r);
        else
            SendMessageA(h, WM_MOVING, 0, (LPARAM)&r);
        if (!W(h))
            break;
        if (EqualRect(&r, &shown) && drawn)
            continue;
        if (full) {
            if (!EqualRect(&r, &w->wr)) {
                SetWindowPos(h, NULL, r.left - pr.left, r.top - pr.top, r.right - r.left, r.bottom - r.top,
                             SWP_NOZORDER | SWP_NOACTIVATE | (sizing ? 0 : SWP_NOSIZE));
                process_paints();
            }
            shown = r;
            drawn = 1;
        } else {
            if (drawn) outline(&shown, b);
            shown = r;
            outline(&shown, b);
            drawn = 1;
        }
    }
    if (!full && drawn)
        outline(&shown, b);
    track_cursor = NULL;
    if (W(h)) {
        RECT to = cancel ? start : (drawn ? shown : w->wr);
        if (!EqualRect(&to, &w->wr))
            SetWindowPos(h, NULL, to.left - pr.left, to.top - pr.top, to.right - to.left, to.bottom - to.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (capture_w == w)
        ReleaseCapture();
    if (old_cap && old_cap != w && W(old_cap->h))
        capture_w = old_cap;
    if (W(h))
        SendMessageA(h, WM_EXITSIZEMOVE, 0, 0);
    process_paints();
}
