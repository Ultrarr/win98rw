/* SPDX-License-Identifier: GPL-2.0-or-later
 * The parts of scroll bars: the arrows and the thumb of SCROLLBAR controls
 * and of windows' own bars of many lengths, thicknesses, ranges and pages,
 * as GetScrollBarInfo tells them, as they are drawn and as the mouse finds
 * them. GUITEST compares a checksum of the records of a group with the one
 * of Windows 98 SE. SCROLBAR.EXE (SCROLBAR_MAIN) is only this, for Windows 98
 * too, where GUITEST does not load, and prints the records:
 *   <V or H> <thickness>x<length> <range> <page> <position>: <arrow> <thumb> <states> <pixels along the bar> <codes by place>
 * docs/cleanroom/scroll-bars.md has the rules. */
#define WINVER 0x0400                   /* the NONCLIENTMETRICS of Windows 98 */
#include "guitest.h"
#ifdef SCROLBAR_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 284
#include "records.h"

static HWND parent;
static int codes;                       /* how many the parent got */
static int first;                       /* the first of them */

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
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

/* what a press at each place sends first, -1 nothing; the thumb's is
 * SB_THUMBTRACK on Windows 98 and SB_THUMBPOSITION here */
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
        if (first == SB_THUMBPOSITION)
            first = SB_THUMBTRACK;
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
    }
    SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof was, &was, 0);
    pump();
    group("other sizes of the system's bars", 0x0EDA5799);
    DestroyWindow(parent);
    pump();
}

#ifdef SCROLBAR_MAIN
RECORDS_MAIN("SCROLBAR", test_scrolbar)
#endif
