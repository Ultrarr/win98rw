/* SPDX-License-Identifier: GPL-2.0-or-later
 * The parts of scroll bars: the arrows and the thumb of SCROLLBAR controls
 * and of windows' own bars of many lengths, thicknesses, ranges and pages,
 * as GetScrollBarInfo tells them, as they are drawn and as the mouse finds
 * them, and what a program hears and a control does while the thumb is
 * dragged or an arrow or the track is held, and every pixel of bars in
 * other colours. GUITEST compares a checksum of the records of a group with the one
 * of Windows 98 SE. SCROLBAR.EXE (SCROLBAR_MAIN) is only this, for Windows 98
 * too, where GUITEST does not load, and prints the records:
 *   <V or H> <thickness>x<length> <range> <page> <position>: <arrow> <thumb> <states> <pixels along the bar> <codes by place>
 * docs/cleanroom/scroll-bars.md has the rules. */
#define WINVER 0x0400                   /* the NONCLIENTMETRICS of Windows 98 */
#include "guitest.h"
#include <commctrl.h>
#ifdef SCROLBAR_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 284
#include "records.h"

static HWND parent;
static int codes;                       /* how many the parent got */
static int first;                       /* the first of them */

/* A drag: the bar, what the program does at the second message, and the
 * control's state after each step. The steps are posted before the press;
 * the hook sees each one leave the queue. */
static struct {
    HWND bar;                           /* NULL: no drag now */
    int kind, meddle, heard, step;
    int held;                           /* not the thumb: Windows 98 has an old nTrackPos then */
    void (*look)(HWND);
} drag;
enum { NOTHING, SET_POS, SET_POS_AT_END, SET_RANGE, SET_PAGE, LET_GO, TAKE_MOUSE, CANCEL, DISABLE, DESTROY, MEDDLES, SCROLL };

static void meddle(int code, int pos)
{
    int n = ++drag.heard, kind = drag.kind;
    SCROLLINFO s = { sizeof s, SIF_ALL, 0, 0, 0, 0, 0 };
    GetScrollInfo(drag.bar, kind, &s);
    P4(drag.held ? " %d/%d at %d" : " %d/%d at %d,%d", code, pos, s.nPos, s.nTrackPos);
    put(GetCapture() == drag.bar ? "" : GetCapture() ? " another's mouse" : " no mouse");
    if ((drag.meddle == SET_POS && code != SB_ENDSCROLL) || (drag.meddle == SET_POS_AT_END && code == SB_THUMBPOSITION))
        SetScrollPos(drag.bar, kind, pos, TRUE);
    if (drag.meddle == SCROLL && code <= SB_PAGEDOWN)
        SetScrollPos(drag.bar, kind, s.nPos + (code & 1 ? 1 : -1) * (code < SB_PAGEUP ? 1 : 100), TRUE);
    if (n != 2)
        return;
    switch (drag.meddle) {
    case SET_RANGE: SetScrollRange(drag.bar, kind, 0, 2000, TRUE); break;
    case SET_PAGE:
        s.fMask = SIF_PAGE;
        s.nPage = 500;
        SetScrollInfo(drag.bar, kind, &s, TRUE);
        break;
    case LET_GO: ReleaseCapture(); break;
    case TAKE_MOUSE: SetCapture(parent); break;
    case CANCEL: SendMessageA(drag.bar, WM_CANCELMODE, 0, 0); break;
    case DISABLE: EnableWindow(drag.bar, FALSE); break;
    case DESTROY: DestroyWindow(drag.bar); break;
    }
}

static LRESULT CALLBACK leaves(int code, WPARAM w, LPARAM l)
{
    const MSG *m = (const MSG *)l;
    if (code >= 0 && w == PM_REMOVE && drag.bar && m->message >= WM_MOUSEFIRST && m->message <= WM_MOUSELAST) {
        if (drag.look)
            drag.look(drag.bar);
        P1(", %d:", ++drag.step);
    }
    return CallNextHookEx(NULL, code, w, l);
}

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if ((m == WM_VSCROLL || m == WM_HSCROLL) && drag.bar && !drag.look)
        meddle(LOWORD(w), (short)HIWORD(w));
    if ((m == WM_VSCROLL || m == WM_HSCROLL) && !codes++)
        first = LOWORD(w);
    return DefWindowProcA(h, m, w, l);
}

static char letter(COLORREF c)
{
    static const struct { char c, index; } of[] = {
        { 'P', COLOR_BTNFACE }, { 'U', COLOR_BTNHIGHLIGHT }, { 'Q', COLOR_BTNSHADOW }, { 'V', COLOR_3DDKSHADOW }, { 'S', COLOR_BTNTEXT },
    };
    for (int i = 0; i < (int)(sizeof of / sizeof of[0]); i++)
        if (GetSysColor(of[i].index) == c)
            return of[i].c;
    return '?';
}

/* a line of pixels along the bar, off from its upper or left edge */
static void pixels(HWND h, int vert, int off, int len)
{
    HDC dc = GetWindowDC(h);
    put(" ");
    for (int i = 0, n; i < len; i += n) {
        COLORREF c = vert ? GetPixel(dc, off, i) : GetPixel(dc, i, off);
        for (n = 1; i + n < len && (vert ? GetPixel(dc, off, i + n) : GetPixel(dc, i + n, off)) == c; n++)
            ;
        char t[2] = { letter(c), 0 };
        put(t);
        if (n > 1)
            P1("%d", n);
    }
    ReleaseDC(h, dc);
}

static void parts(HWND h, LONG id, int vert, int off, int len)
{
    SCROLLBARINFO b;
    zero(&b, sizeof b);
    b.cbSize = sizeof b;
    pump();
    UpdateWindow(h);
    P1("%d", GetScrollBarInfo(h, id, &b));
    P1(" %d", b.dxyLineButton);
    /* Windows 98 has any number for a thumb that does not fit */
    if (b.xyThumbBottom - b.xyThumbTop <= len - 2 * b.dxyLineButton)
        P2(" %d-%d", b.xyThumbTop, b.xyThumbBottom);
    for (int i = 0; i < 6; i++)
        P1(i ? ",%x" : " %x", b.rgstate[i]);
    pixels(h, vert, off, len);
}

/* what a press at each place sends first, -1 nothing */
static void press(HWND h, int vert, int across, int len)
{
    int was = -2;
    for (int i = 0; i < len; i++) {
        LPARAM at = vert ? MAKELONG(across, i) : MAKELONG(i, across);
        codes = 0;
        first = -1;
        PostMessageA(h, WM_LBUTTONUP, 0, at);
        SendMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, at);
        pump();
        if (first != was)
            P2(" %d:%d", i, first);
        was = first;
    }
}

enum { PRESS = 1, DISABLED = 2, NO_RANGE = 4, GREY = 8, ARROW1 = 16, ARROW2 = 32 };

static void bar(int vert, int thick, int len, int lo, int hi, int page, int pos, int how)
{
    HWND h = CreateWindowExA(0, "SCROLLBAR", "", WS_CHILD | WS_VISIBLE | (vert ? SBS_VERT : SBS_HORZ), 4, 4, vert ? thick : len,
                             vert ? len : thick, parent, NULL, GetModuleHandleA(NULL), NULL);
    SCROLLINFO s = { sizeof s, SIF_ALL | (how & GREY ? SIF_DISABLENOSCROLL : 0), lo, hi, (UINT)page, pos, 0 };
    if (!(how & NO_RANGE))
        SetScrollInfo(h, SB_CTL, &s, TRUE);
    if (how & DISABLED)
        EnableWindow(h, FALSE);
    if (how & (ARROW1 | ARROW2))
        EnableScrollBar(h, SB_CTL, (how & ARROW1 ? ESB_DISABLE_LTUP : 0) | (how & ARROW2 ? ESB_DISABLE_RTDN : 0));
    put(vert ? "V" : "H");
    P2(" %dx%d", thick, len);
    P4(" %d..%d %d %d: ", lo, hi, page, pos);
    parts(h, OBJID_CLIENT, vert, thick / 2, len);
    if (how & PRESS)
        press(h, vert, thick / 2, len);
    end_rec();
    DestroyWindow(h);
}

static void window_bar(int vert, int len, int page, int pos, int how)
{
    enum { ACROSS = 60 };
    HWND h = CreateWindowExA(WS_EX_TOPMOST, "BARPARENT", "", WS_POPUP | WS_VISIBLE | (vert ? WS_VSCROLL : WS_HSCROLL), 4, 4,
                             vert ? ACROSS : len, vert ? len : ACROSS, NULL, NULL, GetModuleHandleA(NULL), NULL);
    SCROLLINFO s = { sizeof s, SIF_ALL | (how & GREY ? SIF_DISABLENOSCROLL : 0), 0, 100, (UINT)page, pos, 0 };
    if (!(how & NO_RANGE))
        SetScrollInfo(h, vert ? SB_VERT : SB_HORZ, &s, TRUE);
    if (page > 100)
        ShowScrollBar(h, vert ? SB_VERT : SB_HORZ, TRUE);
    if (how & DISABLED)
        EnableWindow(h, FALSE);
    put(vert ? "window V" : "window H");
    P4(" %d %d %d %d: ", len, page, pos, how);
    parts(h, vert ? OBJID_VSCROLL : OBJID_HSCROLL, vert, ACROSS - GetSystemMetrics(vert ? SM_CXVSCROLL : SM_CYHSCROLL) / 2, len);
    end_rec();
    DestroyWindow(h);
}

/* The press at p (o is the corner of the window's inside), which goes on
 * until the messages posted before it are read. */
static void pressed_at(HWND h, int kind, int vert, POINT p, POINT o)
{
    drag.bar = h;
    drag.kind = kind;
    drag.heard = drag.step = 0;
    if (kind == SB_CTL)
        SendMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x - o.x, p.y - o.y));
    else
        SendMessageA(h, WM_NCLBUTTONDOWN, vert ? HTVSCROLL : HTHSCROLL, MAKELPARAM(p.x, p.y));
    if (drag.look)
        drag.look(h);
    drag.bar = NULL;
    drag.look = NULL;
    put(IsWindow(h) ? " end" : " gone");
    if (GetCapture()) {
        put(" with the mouse");
        ReleaseCapture();
    }
    MSG m;                              /* what a drag cut short left */
    while (PeekMessageA(&m, NULL, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE))
        ;
}

/* The thumb is pressed 3 pixels from its start and goes by the steps (along
 * the bar, across it). */
static void pull(HWND h, int kind, int vert, const int (*steps)[2], int n)
{
    LONG id = kind == SB_CTL ? OBJID_CLIENT : vert ? OBJID_VSCROLL : OBJID_HSCROLL;
    SCROLLBARINFO b;
    zero(&b, sizeof b);
    b.cbSize = sizeof b;
    pump();
    UpdateWindow(h);
    GetScrollBarInfo(h, id, &b);
    RECT r = b.rcScrollBar;
    POINT p, o = { 0, 0 };
    p.x = vert ? (r.left + r.right) / 2 : r.left + b.xyThumbTop + 3;
    p.y = vert ? r.top + b.xyThumbTop + 3 : (r.top + r.bottom) / 2;
    ClientToScreen(h, &o);
    LPARAM at = 0;
    for (int i = 0; i < n; i++) {
        at = MAKELPARAM(p.x - o.x + steps[i][vert], p.y - o.y + steps[i][!vert]);
        PostMessageA(h, WM_MOUSEMOVE, MK_LBUTTON, at);
    }
    PostMessageA(h, WM_LBUTTONUP, 0, at);
    P2(" thumb %d-%d:", b.xyThumbTop, b.xyThumbBottom);
    pressed_at(h, kind, vert, p, o);
}

static int kind_of(int own, int vert) { return own ? (vert ? SB_VERT : SB_HORZ) : SB_CTL; }

/* a SCROLLBAR control, or a window with a bar of its own and no border:
 * Windows 98 takes places that were posted to such a window from its corner */
static HWND bar_to_drag(int own, int vert, int thick, int len, int max, int page, int pos)
{
    HWND h = own ? CreateWindowExA(WS_EX_TOPMOST, "BARPARENT", "", WS_POPUP | WS_VISIBLE | (vert ? WS_VSCROLL : WS_HSCROLL), 90, 90,
                                   vert ? 60 : len, vert ? len : 60, NULL, NULL, GetModuleHandleA(NULL), NULL)
                 : CreateWindowExA(0, "SCROLLBAR", "", WS_CHILD | WS_VISIBLE | (vert ? SBS_VERT : SBS_HORZ), 70, 70, vert ? thick : len,
                                   vert ? len : thick, parent, NULL, GetModuleHandleA(NULL), NULL);
    SCROLLINFO s = { sizeof s, SIF_ALL, 0, max, (UINT)page, pos, 0 };
    SetScrollInfo(h, kind_of(own, vert), &s, TRUE);
    put(own ? "own " : "");
    put(vert ? "V" : "H");
    P2(" %dx%d", thick, len);
    P4(" 0..%d %d %d", max, page, pos, 0);
    return h;
}

/* over each of the four borders where the thumb goes home, and back */
static void far_away(int own, int vert, int thick, int len)
{
    HWND h = bar_to_drag(own, vert, thick, len, 1000, 0, 300);
    SCROLLBARINFO b;
    zero(&b, sizeof b);
    b.cbSize = sizeof b;
    GetScrollBarInfo(h, own ? (vert ? OBJID_VSCROLL : OBJID_HSCROLL) : OBJID_CLIENT, &b);
    RECT r = b.rcScrollBar;
    int t = vert ? r.right - r.left : r.bottom - r.top, arrow = GetSystemMetrics(vert ? SM_CYVSCROLL : SM_CXHSCROLL);
    int lo = -(b.xyThumbTop + 3) - 2 * arrow, hi = lo + len + 4 * arrow, up = -(t / 2) - 2 * t, down = up + 5 * t;
    int steps[][2] = {
        { 9, 0 }, { lo, 0 }, { lo - 1, 0 }, { lo, 0 }, { hi - 1, 0 }, { hi, 0 }, { hi - 1, 0 },
        { 9, up }, { 9, up - 1 }, { 10, up }, { 9, down - 1 }, { 9, down }, { 11, down - 1 }, { 9, 5000 },
    };
    pull(h, kind_of(own, vert), vert, steps, sizeof steps / sizeof steps[0]);
    end_rec();
    DestroyWindow(h);
}

static void meddled(int own, int vert, int how)
{
    static const int steps[][2] = { { 10, 0 }, { 30, 0 }, { 30, 3000 }, { 40, 0 }, { 50, 1 } };
    HWND h = bar_to_drag(own, vert, 16, 200, 1000, 0, 300);
    P1(" does %d", how);
    drag.meddle = how;
    pull(h, kind_of(own, vert), vert, steps, sizeof steps / sizeof steps[0]);
    drag.meddle = NOTHING;
    if (IsWindow(h)) {
        P1(" pos %d", GetScrollPos(h, kind_of(own, vert)));
        DestroyWindow(h);
    }
    end_rec();
}

/* A part of the bar 0..1000 with a page of 100 is pressed at the first of
 * the steps, the others are posted: a message, a place along the bar, one
 * across it. The program scrolls by 1 or 100. */
struct at { UINT m; int along, across; };
static void hold(int own, int vert, int pos, int how, const struct at *steps, int n)
{
    enum { THICK = 16, LEN = 200 };
    HWND h = bar_to_drag(own, vert, THICK, LEN, 1000, 100, pos);
    int kind = kind_of(own, vert);
    SCROLLBARINFO b;
    zero(&b, sizeof b);
    b.cbSize = sizeof b;
    pump();
    UpdateWindow(h);
    GetScrollBarInfo(h, own ? (vert ? OBJID_VSCROLL : OBJID_HSCROLL) : OBJID_CLIENT, &b);
    RECT r = b.rcScrollBar;
    POINT p[16], o = { 0, 0 };
    ClientToScreen(h, &o);
    P2(" does %d, held at %d:", how, steps[0].along);
    for (int i = 0; i < n; i++) {
        p[i].x = r.left + (vert ? steps[i].across : steps[i].along);
        p[i].y = r.top + (vert ? steps[i].along : steps[i].across);
        if (i)
            PostMessageA(h, steps[i].m, MK_LBUTTON, MAKELPARAM(p[i].x - o.x, p[i].y - o.y));
    }
    PostMessageA(h, WM_LBUTTONUP, 0, MAKELPARAM(p[n - 1].x - o.x, p[n - 1].y - o.y));
    drag.meddle = how;
    drag.held = 1;
    pressed_at(h, kind, vert, p[0], o);
    drag.meddle = drag.held = 0;
    if (IsWindow(h)) {
        P1(" pos %d", GetScrollPos(h, kind));
        DestroyWindow(h);
    }
    end_rec();
}

#define HOLD(own, vert, pos, how, steps) hold(own, vert, pos, how, steps, sizeof steps / sizeof steps[0])
enum { M = WM_MOUSEMOVE };
static const struct at arrow[] = { { 0, 5, 5 }, { M, 6, 6 }, { M, 5, 30 }, { M, 5, 40 }, { M, 5, 5 }, { M, 6, 5 }, { M, 100, 5 }, { M, 6, 5 } };

static void holds(int own, int vert)
{
    static const struct at last[] = { { 0, 195, 5 }, { M, 195, -1 }, { M, 195, 0 }, { M, 184, 5 }, { M, 183, 5 }, { M, 184, 5 }, { M, 199, 15 }, { M, 200, 15 }, { M, 199, 15 }, { M, 199, 16 } };
    static const struct at first[] = { { 0, 5, 5 }, { M, -1, 5 }, { M, 0, 5 }, { M, 15, 5 }, { M, 16, 5 }, { M, 15, 0 }, { M, 15, -1 }, { M, 5, 15 }, { M, 5, 16 } };
    static const struct at others[] = { { 0, 5, 5 }, { M, 5, 40 }, { WM_RBUTTONDOWN, 5, 5 }, { M, 5, 5 }, { M, 5, 40 }, { WM_RBUTTONUP, 5, 5 }, { M, 5, 40 },
                                        { WM_LBUTTONDOWN, 5, 5 }, { M, 5, 40 }, { WM_LBUTTONDBLCLK, 5, 5 }, { WM_LBUTTONDOWN, 5, 5 }, { WM_MBUTTONDOWN, 5, 5 } };
    static const struct at page[] = { { 0, 150, 5 }, { M, 151, 5 }, { M, 150, 40 }, { M, 150, 5 }, { M, 190, 5 }, { M, 170, 5 }, { M, 25, 5 }, { M, 170, 5 } };
    static const struct at reach[] = { { 0, 75, 5 }, { M, 75, 40 }, { M, 75, 5 }, { M, 76, 5 }, { M, 75, 40 }, { M, 75, 5 }, { M, 110, 5 }, { M, 30, 5 }, { M, 160, 5 }, { M, 160, 40 }, { M, 160, 5 } };
    static const struct at back[] = { { 0, 100, 5 }, { M, 100, 40 }, { M, 100, 5 }, { M, 100, 40 }, { M, 100, 5 }, { M, 190, 5 }, { M, 30, 5 }, { M, 5, 5 } };
    HOLD(own, vert, 500, SCROLL, arrow);
    HOLD(own, vert, 500, NOTHING, first);
    HOLD(own, vert, 500, NOTHING, last);
    HOLD(own, vert, 500, SCROLL, others);
    HOLD(own, vert, 200, NOTHING, page);
    HOLD(own, vert, 200, SCROLL, reach);
    HOLD(own, vert, 700, SCROLL, back);
}

/* How a bar looks, every pixel: the colours of the system are set to ones
 * of the 20 that each palette has, none of them another one's opposite. A
 * small letter is an inverted colour. */
static const struct { char c; int index; COLORREF set; } paints[] = {
    { 'P', COLOR_BTNFACE, RGB(192, 192, 192) },   { 'U', COLOR_BTNHIGHLIGHT, 0 },
    { 'Q', COLOR_BTNSHADOW, RGB(0, 128, 0) },     { 'V', COLOR_3DDKSHADOW, RGB(128, 0, 128) },
    { 'L', COLOR_3DLIGHT, RGB(128, 0, 0) },       { 'S', COLOR_BTNTEXT, RGB(255, 0, 0) },
    { 'B', COLOR_SCROLLBAR, 0 },                  { 'W', COLOR_WINDOW, RGB(192, 220, 192) },
    { 'F', COLOR_WINDOWFRAME, RGB(166, 202, 240) },
};
enum { PAINTS = sizeof paints / sizeof paints[0] };
static DWORD seen_as[2][PAINTS];            /* on this screen, and inverted there */

static void read_pixels(HDC dc, HBITMAP bm, int cx, int cy, DWORD *bits)
{
    BITMAPINFO bi;
    zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = cx;
    bi.bmiHeader.biHeight = -cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    GetDIBits(dc, bm, 0, (UINT)cy, bits, &bi, DIB_RGB_COLORS);
}

static void set_paints(COLORREF light, COLORREF track)
{
    int index[PAINTS];
    COLORREF c[PAINTS];
    for (int i = 0; i < PAINTS; i++) {
        index[i] = paints[i].index;
        c[i] = index[i] == COLOR_BTNHIGHLIGHT ? light : index[i] == COLOR_SCROLLBAR ? track : paints[i].set;
    }
    SetSysColors(PAINTS, index, c);
    pump();
    HDC dc = GetDC(NULL), mem = CreateCompatibleDC(dc);
    for (int i = 0; i < 2 * PAINTS; i++) {
        HBITMAP bm = CreateCompatibleBitmap(dc, 1, 1);
        HGDIOBJ old = SelectObject(mem, bm);
        SetPixel(mem, 0, 0, c[i % PAINTS]);
        if (i >= PAINTS)
            PatBlt(mem, 0, 0, 1, 1, DSTINVERT);
        SelectObject(mem, old);
        read_pixels(dc, bm, 1, 1, &seen_as[i / PAINTS][i % PAINTS]);
        DeleteObject(bm);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, dc);
}

static char paint_of(DWORD c)
{
    for (int i = 0; i < 2 * PAINTS; i++)
        if (!((seen_as[i / PAINTS][i % PAINTS] ^ c) & 0xFFFFFF))
            return (char)(paints[i % PAINTS].c + (i < PAINTS ? 0 : 'a' - 'A'));
    return '?';
}

/* The rows from top to bottom, each after a "/": runs of a colour with
 * their length, two colours in turn as "PU~length"; "=" is the row above
 * again, "-" the one above that. */
static void picture(HWND h, const RECT *bar)
{
    enum { MOST = 100 };
    static char row[3][MOST];
    static DWORD bits[MOST * MOST];
    int cx = bar->right - bar->left, cy = bar->bottom - bar->top, same = 0;
    char last = 0;
    RECT w;
    GetWindowRect(h, &w);
    HDC dc = GetWindowDC(h), mem = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, cx, cy);
    HGDIOBJ old = SelectObject(mem, bm);
    BitBlt(mem, 0, 0, cx, cy, dc, bar->left - w.left, bar->top - w.top, SRCCOPY);
    SelectObject(mem, old);
    read_pixels(dc, bm, cx, cy, bits);
    DeleteObject(bm);
    DeleteDC(mem);
    ReleaseDC(h, dc);
    for (int y = 0; y <= cy; y++) {
        char *r = row[y % 3], how = 0;
        if (y < cy) {
            for (int x = 0; x < cx; x++)
                r[x] = paint_of(bits[y * cx + x]);
            for (int back = 2; back; back--) {
                int x = 0;
                while (y >= back && x < cx && r[x] == row[(y + 3 - back) % 3][x])
                    x++;
                if (x == cx)
                    how = back == 1 ? '=' : '-';
            }
        }
        if (same && how != last) {
            char t[2] = { last, 0 };
            put(t);
            if (same > 1)
                P1("%d", same);
            same = 0;
        }
        last = how;
        if (how) {
            same++;
            continue;
        }
        put(y < cy ? "/" : "");
        for (int x = 0, n; y < cy && x < cx; x += n) {
            char t[4] = { r[x], 0, 0, 0 };
            for (n = 1; x + n < cx && r[x + n] == r[x]; n++)
                ;
            if (n == 1) {
                while (x + n < cx && r[x + n] != r[x + n - 1] && (n < 2 || r[x + n] == r[x + n - 2]))
                    n++;
                if (n > 3)
                    t[1] = r[x + 1], t[2] = '~';
                else
                    n = 1;
            }
            put(t);
            if (n > 1)
                P1("%d", n);
        }
    }
}

static int while_held;                      /* what the program does when a part is pressed */
enum { MOVE_THUMB = 1, OTHER_RANGE };

static void bar_place(HWND h, int kind, RECT *r)
{
    SCROLLBARINFO b;
    zero(&b, sizeof b);
    b.cbSize = sizeof b;
    GetScrollBarInfo(h, kind == SB_CTL ? OBJID_CLIENT : kind == SB_VERT ? OBJID_VSCROLL : OBJID_HSCROLL, &b);
    *r = b.rcScrollBar;
}

static void look_bar(HWND h)
{
    RECT r;
    bar_place(h, drag.kind, &r);
    put(" ");
    picture(h, &r);
    if (drag.step || !while_held)
        return;
    if (while_held == MOVE_THUMB)
        SetScrollPos(h, drag.kind, 80, TRUE);
    else
        SetScrollRange(h, drag.kind, 0, 300, TRUE);
    put(" then ");
    picture(h, &r);
}

/* A bar 0..100 at x, y with the arrows of off disabled, as it is and, with
 * steps, at each message of a press: places along the bar and across it. */
static void looks(int own, int vert, int x, int thick, int len, int page, int pos, int off, const int (*steps)[2], int n)
{
    HWND h = own ? CreateWindowExA(WS_EX_TOPMOST, "BARPARENT", "", WS_POPUP | WS_VISIBLE | (vert ? WS_VSCROLL : WS_HSCROLL), x, 90,
                                   vert ? 60 : len, vert ? len : 60, NULL, NULL, GetModuleHandleA(NULL), NULL)
                 : CreateWindowExA(0, "SCROLLBAR", "", WS_CHILD | WS_VISIBLE | (vert ? SBS_VERT : SBS_HORZ), x, 70, vert ? thick : len,
                                   vert ? len : thick, parent, NULL, GetModuleHandleA(NULL), NULL);
    int kind = kind_of(own, vert);
    SCROLLINFO s = { sizeof s, SIF_ALL, 0, 100, (UINT)page, pos, 0 };
    SetScrollInfo(h, kind, &s, TRUE);
    if (off & 4)
        EnableWindow(h, FALSE);
    else if (off)
        EnableScrollBar(h, (UINT)kind, (UINT)off);
    pump();
    UpdateWindow(h);
    put(own ? "own " : "");
    put(vert ? "V" : "H");
    P2(" at %d %d", x, thick);
    P4("x%d %d %d off %d", len, page, pos, off);
    P2(" does %d from %d:", while_held, n ? steps[0][0] : -1);
    drag.kind = kind;
    drag.step = 0;
    RECT r;
    bar_place(h, kind, &r);
    if (n) {
        POINT p[8], o = { 0, 0 };
        ClientToScreen(h, &o);
        for (int i = 0; i < n; i++) {
            p[i].x = r.left + steps[i][vert];
            p[i].y = r.top + steps[i][!vert];
            if (i)
                PostMessageA(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(p[i].x - o.x, p[i].y - o.y));
        }
        PostMessageA(h, WM_LBUTTONUP, 0, MAKELPARAM(p[n - 1].x - o.x, p[n - 1].y - o.y));
        drag.look = look_bar;
        pressed_at(h, kind, vert, p[0], o);
    } else
        look_bar(h);
    end_rec();
    DestroyWindow(h);
}

static void all_looks(void)
{
    static const COLORREF ways[][2] = {     /* the highlight, the bar's colour */
        { RGB(255, 255, 255), RGB(128, 128, 0) }, { RGB(255, 255, 255), RGB(192, 192, 192) },
        { RGB(255, 255, 0), RGB(128, 128, 0) },   { RGB(255, 255, 0), RGB(192, 192, 192) },
        { RGB(255, 255, 255), RGB(255, 255, 255) }, { RGB(255, 255, 0), RGB(255, 255, 0) },
        { RGB(192, 192, 192), RGB(128, 128, 0) },   { 0, 0 },
    };
    static const int thick[] = { 13, 16, 17, 24 };
    static const int held_at[] = { 5, 20, 75, 95 };
    int index[PAINTS];
    COLORREF was[PAINTS];
    for (int i = 0; i < PAINTS; i++)
        was[i] = GetSysColor(index[i] = paints[i].index);
    for (int way = 0; way < (int)(sizeof ways / sizeof ways[0]); way++) {
        set_paints(ways[way][0], ways[way][1]);
        for (int own = 0; own < 2; own++)
            for (int v = 0; v < 2; v++) {
                for (int off = 0; off < (own ? 4 : 5); off++)
                    for (int k = 0; k < (own || way ? 1 : 4); k++)
                        looks(own, v, 70 + (off & 1), thick[k], 100, 0, 50, off, NULL, 0);
                if (!own)
                    looks(own, v, 70, 16, 100, 101, 0, 0, NULL, 0);
                looks(own, v, 70, 16, 40, 0, 50, 0, NULL, 0);
                for (int i = 0; i < 4; i++) {
                    const int steps[][2] = { { held_at[i], 5 }, { held_at[i], 60 }, { held_at[i], 5 }, { held_at[i], 60 } };
                    for (int k = 0; k < (own || way ? 1 : 4); k++)
                        looks(own, v, 70 + (k & 1), thick[k], 100, 0, 50, 0, steps, 4);
                    if (way)
                        continue;
                    for (while_held = MOVE_THUMB; while_held <= OTHER_RANGE; while_held++)
                        looks(own, v, 71, 16, 100, 0, 50, 0, steps, 4);
                    while_held = 0;
                    if (i == 0 || i == 3) {
                        looks(own, v, 70, 16, 100, 0, 50, i ? 1 : 2, steps, 4);
                        for (int n = 20; n <= 36 && !own; n += 4) {
                            const int small[][2] = { { i ? n - 2 : 2, 5 }, { 2, 60 } };
                            looks(own, v, 70, 16, n, 0, 50, 0, small, 2);
                        }
                    }
                }
                const int drags[][2] = { { 48, 5 }, { 58, 5 }, { 38, 5 } };
                looks(own, v, 70, 16, 100, 0, 50, 0, drags, 3);
            }
    }
    SetSysColors(PAINTS, index, was);
    pump();
}

static void look_list(HWND h) { P1(" top %d", SendMessageA(h, LB_GETTOPINDEX, 0, 0)); }
static void look_wide(HWND h) { P1(" at %d", GetScrollPos(h, SB_HORZ)); }
static void look_edit(HWND h) { P1(" top %d", SendMessageA(h, EM_GETFIRSTVISIBLELINE, 0, 0)); }
static void look_view(HWND h) { P1(" top %d", SendMessageA(h, LVM_GETTOPINDEX, 0, 0)); }
static void look_tree(HWND h)
{
    TVITEMA i;
    zero(&i, sizeof i);
    i.mask = TVIF_PARAM;
    i.hItem = (HTREEITEM)SendMessageA(h, TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0);
    SendMessageA(h, TVM_GETITEMA, 0, (LPARAM)&i);
    P1(" top %d", i.lParam);
}

static HFONT font;
static HWND control(const char *cls, DWORD style)
{
    HWND h = CreateWindowExA(0, cls, "", WS_CHILD | WS_VISIBLE | style, 30, 30, 200, 160, parent, (HMENU)7, GetModuleHandleA(NULL), NULL);
    SendMessageA(h, WM_SETFONT, (WPARAM)font, 0);
    put(cls);
    return h;
}
static void pull_control(HWND h, int vert, void (*look)(HWND))
{
    static const int steps[][2] = { { 1, 0 }, { 10, 0 }, { 25, 3 }, { 25, 200 }, { 26, 200 }, { 40, 5 }, { 300, 0 }, { -20, 0 }, { 30, 0 } };
    put(vert ? " V" : " H");
    drag.look = look;
    pull(h, kind_of(1, vert), vert, steps, sizeof steps / sizeof steps[0]);
    look(h);
    end_rec();
    DestroyWindow(h);
}

/* a dropped list stays when its bar is let go, and has the mouse again */
static void pull_dropped(void)
{
    HWND h = control("COMBOBOX", WS_VSCROLL | CBS_DROPDOWNLIST);
    for (int i = 0; i < 100; i++)
        SendMessageA(h, CB_ADDSTRING, 0, (LPARAM) "item");
    SendMessageA(h, CB_SHOWDROPDOWN, TRUE, 0);
    pump();
    HWND list = GetCapture();
    if (list) {
        SCROLLBARINFO b;
        zero(&b, sizeof b);
        b.cbSize = sizeof b;
        GetScrollBarInfo(list, OBJID_VSCROLL, &b);
        POINT p = { (b.rcScrollBar.left + b.rcScrollBar.right) / 2, b.rcScrollBar.top + b.xyThumbTop + 3 };
        ScreenToClient(list, &p);
        PostMessageA(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(p.x, p.y + 60));
        PostMessageA(list, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y + 60));
        SendMessageA(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
        P2(" dropped %d, scrolled %d", SendMessageA(h, CB_GETDROPPEDSTATE, 0, 0), SendMessageA(h, CB_GETTOPINDEX, 0, 0) > 20);
        P1(", has the mouse %d", GetCapture() == list);
    }
    SendMessageA(h, CB_SHOWDROPDOWN, FALSE, 0);
    end_rec();
    DestroyWindow(h);
}

static void controls(void)
{
    enum { ITEMS = 100 };
    static char text[ITEMS * 60];
    char t[60];
    HWND h;
    void (WINAPI *init)(void);
    *(FARPROC *)&init = GetProcAddress(LoadLibraryA("COMCTL32.DLL"), "InitCommonControls");
    init();
    font = CreateFontA(16, 8, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, FIXED_PITCH | FF_MODERN, "Courier New");
    for (int k = 0; k < 2; k++) {
        h = control("LISTBOX", k ? WS_HSCROLL | LBS_MULTICOLUMN : WS_VSCROLL);
        for (int i = 0; i < ITEMS; i++) {
            wsprintfA(t, "item %d", i);
            SendMessageA(h, LB_ADDSTRING, 0, (LPARAM)t);
        }
        if (k)
            SendMessageA(h, LB_SETCOLUMNWIDTH, 80, 0);
        SendMessageA(h, LB_SETTOPINDEX, 30, 0);
        pull_control(h, !k, look_list);
    }
    h = control("LISTBOX", WS_HSCROLL);
    SendMessageA(h, LB_ADDSTRING, 0, (LPARAM) "wide");
    SendMessageA(h, LB_SETHORIZONTALEXTENT, 700, 0);
    pull_control(h, 0, look_wide);

    int n = 0;
    for (int i = 0; i < ITEMS; i++)
        n += wsprintfA(text + n, "line %d is wider than the control\r\n", i);
    h = control("EDIT", WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL);
    SetWindowTextA(h, text);
    SendMessageA(h, EM_LINESCROLL, 0, 20);
    pull_control(h, 1, look_edit);

    h = control(WC_LISTVIEWA, LVS_REPORT);
    LVCOLUMNA c;
    zero(&c, sizeof c);
    c.mask = LVCF_WIDTH;
    c.cx = 120;
    SendMessageA(h, LVM_INSERTCOLUMNA, 0, (LPARAM)&c);
    for (int i = 0; i < ITEMS; i++) {
        LVITEMA it;
        zero(&it, sizeof it);
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = t;
        wsprintfA(t, "item %d", i);
        SendMessageA(h, LVM_INSERTITEMA, 0, (LPARAM)&it);
    }
    pull_control(h, 1, look_view);

    h = control(WC_TREEVIEWA, TVS_HASLINES);
    for (int i = 0; i < ITEMS; i++) {
        TVINSERTSTRUCTA it;
        zero(&it, sizeof it);
        it.hInsertAfter = TVI_LAST;
        it.item.mask = TVIF_TEXT | TVIF_PARAM;
        it.item.lParam = i;
        it.item.pszText = t;
        wsprintfA(t, "item %d", i);
        SendMessageA(h, TVM_INSERTITEMA, 0, (LPARAM)&it);
    }
    pull_control(h, 1, look_tree);
    pull_dropped();
    DeleteObject(font);
}

void test_scrolbar(void)
{
    WNDCLASSA c;
    zero(&c, sizeof c);
    c.lpfnWndProc = parent_proc;
    c.hInstance = GetModuleHandleA(NULL);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    c.lpszClassName = "BARPARENT";
    RegisterClassA(&c);
    parent = CreateWindowExA(WS_EX_TOPMOST, "BARPARENT", "", WS_POPUP | WS_VISIBLE, 20, 20, 320, 240, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(parent);
    pump();

    static const int thick[] = { 6, 10, 13, 16, 20, 30, 50 };
    for (int v = 0; v < 2; v++)
        for (int i = 0; i < (int)(sizeof thick / sizeof thick[0]); i++)
            for (int n = 4; n <= 64; n += thick[i] == 20 ? 1 : 5)
                if (n / 2 != 8)         /* the sign of so small a button differs (frame-controls.md) */
                    bar(v, thick[i], n, 0, 100, 0, 50, 0);
    group("arrows by thickness and length", 0xED27D9FA);

    for (int v = 0; v < 2; v++) {
        for (int page = 0; page <= 102; page += page < 4 ? 1 : 14)
            for (int pos = 0; pos <= 100; pos += 25) {
                bar(v, 25, 100, 0, 100, page, pos, 0);
                bar(v, 12, 51, -20, 80, page, pos - 20, 0);
            }
        for (int page = 1; page < 1000; page = page * 5 / 3 + 1)
            bar(v, 20, 175, 0, 1000, page, 333, 0);
        bar(v, 20, 100, 5, 5, 0, 5, 0);
        bar(v, 20, 100, 5, 5, 1, 5, 0);
        bar(v, 20, 100, 0, 1, 0, 1, 0);
        bar(v, 20, 100, 0, 2000000000, 0, 1000000000, 0);
        bar(v, 20, 100, -2000000000, 2000000000, 0, 0, 0);
        bar(v, 20, 100, 0, 2000000000, 1000000000, 300000000, 0);
    }
    group("the thumb by range and page", 0x0635A36A);

    for (int v = 0; v < 2; v++) {
        bar(v, 10, 80, 0, 100, 0, 50, PRESS);
        bar(v, 30, 80, 0, 100, 20, 50, PRESS);
        bar(v, 20, 9, 0, 100, 0, 50, PRESS);
        bar(v, 20, 40, 0, 100, 0, 50, PRESS);
        bar(v, 20, 48, 0, 100, 0, 50, PRESS);
        bar(v, 20, 49, 0, 100, 0, 50, PRESS);
        bar(v, 20, 60, 0, 100, 101, 0, PRESS);
        bar(v, 20, 60, 0, 0, 0, 0, PRESS | NO_RANGE);
        bar(v, 20, 60, 0, 100, 101, 0, PRESS | GREY);
        bar(v, 20, 60, 0, 100, 0, 50, PRESS | DISABLED);
        bar(v, 20, 60, 0, 100, 0, 50, PRESS | ARROW1);
        bar(v, 20, 60, 0, 100, 0, 50, PRESS | ARROW2);
        bar(v, 20, 60, 0, 100, 0, 50, PRESS | ARROW1 | ARROW2);
    }
    group("where the mouse is", 0xE94770CF);

    for (int v = 0; v < 2; v++) {
        for (int n = 4; n <= 64; n += 3)
            if (n / 2 != 8)
                window_bar(v, n, 0, 50, 0);
        for (int page = 1; page <= 101; page += 20)
            window_bar(v, 130, page, 30, 0);
        window_bar(v, 100, 0, 0, NO_RANGE);
        window_bar(v, 100, 101, 0, GREY);
        window_bar(v, 100, 0, 50, DISABLED);
    }
    group("bars of windows", 0x30C68B56);

    HHOOK hook = SetWindowsHookExA(WH_GETMESSAGE, leaves, NULL, GetCurrentThreadId());
    NONCLIENTMETRICSA was, m;
    zero(&was, sizeof was);
    was.cbSize = sizeof was;
    SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof was, &was, 0);
    m = was;
    for (int i = 0; i < 2; i++) {       /* the length and the thickness of the system's arrows */
        m.iScrollWidth = i ? 12 : 24;
        m.iScrollHeight = i ? 22 : 14;
        SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof m, &m, 0);
        pump();
        for (int v = 0; v < 2; v++)
            for (int n = 25; n <= 100; n += 25) {
                bar(v, 18, n, 0, 100, 0, 50, 0);
                bar(v, 18, n, 0, 100, 30, 50, 0);
                window_bar(v, n, 0, 50, 0);
            }
        for (int v = 0; v < 2; v++) {
            far_away(0, v, 18, 120);
            far_away(1, v, 0, 120);
        }
    }
    SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof was, &was, 0);
    pump();
    group("other sizes of the system's bars", 0x5843D223);

    for (int v = 0; v < 2; v++) {
        static const struct { int len, max, page, pos; } of[] = {
            { 200, 10, 0, 3 }, { 200, 3, 0, 1 }, { 200, 1000, 0, 300 }, { 200, 100, 30, 20 }, { 70, 30000, 0, 20000 },
            { 200, 60000, 0, 40000 }, { 200, 100, 0, 0 }, { 200, 100, 0, 100 },
        };
        static const int steps[][2] = {
            { 0, 0 }, { 0, 1 }, { 1, 0 }, { 2, 0 }, { 5, 0 }, { 8, 0 }, { 12, 0 }, { 0, 0 }, { -1, 0 }, { -9, 3 }, { -1, 500 }, { 60, 0 }, { 0, 500 },
        };
        for (int i = 0; i < (int)(sizeof of / sizeof of[0]); i++)
            for (int own = 0; own < 2; own++) {
                HWND h = bar_to_drag(own, v, 16, of[i].len, of[i].max, of[i].page, of[i].pos);
                pull(h, kind_of(own, v), v, steps, sizeof steps / sizeof steps[0]);
                end_rec();
                DestroyWindow(h);
            }
        far_away(0, v, 6, 200);
        far_away(0, v, 16, 80);
        far_away(0, v, 40, 200);
        far_away(1, v, 0, 200);
    }
    group("dragging the thumb", 0xFD04EC94);

    controls();
    group("controls while the thumb is dragged", 0xB8D70108);

    for (int own = 0; own < 2; own++)
        for (int v = 0; v < 2; v++) {
            holds(own, v);
            HOLD(own, v, 500, SET_RANGE, arrow);
            HOLD(own, v, 500, SET_PAGE, arrow);
            HOLD(own, v, 500, CANCEL, arrow);
            if (!own)
                HOLD(own, v, 500, DISABLE, arrow);
        }
    group("holding an arrow or the track", 0x2C0BB774);

    all_looks();
    group("every pixel of a bar", 0xB0D464ED);

    /* last: destroying a window whose bar is dragged leaves Windows 98 unsound */
    for (int own = 0; own < 2; own++)
        for (int v = 0; v < 2; v++)
            for (int how = NOTHING; how < MEDDLES; how++)
                if (!own || how != TAKE_MOUSE)  /* after that Windows 98 drags no window's thumb any more */
                    meddled(own, v, how);
    group("the program while the thumb is dragged", 0x92544064);
    UnhookWindowsHookEx(hook);
    DestroyWindow(parent);
    pump();
}

#ifdef SCROLBAR_MAIN
RECORDS_MAIN("SCROLBAR", test_scrolbar)
#endif
