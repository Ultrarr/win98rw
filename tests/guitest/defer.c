/* SPDX-License-Identifier: GPL-2.0-or-later
 * BeginDeferWindowPos, DeferWindowPos, EndDeferWindowPos: when the windows
 * move, the order of the messages, what is erased and painted, windows
 * inside the ones that move, wrong and destroyed windows. The expected
 * lines are what Windows 98 SE gives. DEFERTST.EXE (DEFER_MAIN) is only
 * these, for Windows 98 too, where GUITEST does not load. */
#include "guitest.h"

static char seq[600];
static int nseq, mode, erases;          /* erases: of the parent, since setup() */
static HWND par, kid[4], sub[2], other;
#define PLACE (SWP_NOZORDER | SWP_NOACTIVATE)

static void puts_(const char *s)
{
    for (; *s && nseq < (int)sizeof seq - 1; s++)
        seq[nseq++] = *s;
    seq[nseq] = 0;
}

static char name(HWND h)
{
    for (int i = 0; i < 4; i++)
        if (h == kid[i])
            return (char)('0' + i);
    return h == par ? 'P' : h == other ? 'O' : h == sub[0] ? 'x' : h == sub[1] ? 'y' : '?';
}

static void ev(HWND h, const char *what)
{
    char b[4] = { ' ', name(h), 0 };
    puts_(b);
    puts_(what);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[64];
    RECT r;
    switch (m) {
    case WM_WINDOWPOSCHANGING:
        ev(h, "g");
        if (mode == 1 && h == kid[1])
            ((WINDOWPOS *)lp)->x += 7;
        if (mode == 2 && h == kid[1])
            DestroyWindow(kid[2]);
        break;
    case WM_WINDOWPOSCHANGED:
        /* mode 5: the activation raises the window with SWP_NOACTIVATE here, without it on SE */
        wsprintfA(b, "d%X", ((WINDOWPOS *)lp)->flags & (mode == 5 ? ~SWP_NOACTIVATE : ~0U));
        ev(h, b);
        if (mode == 3 && h == kid[1])
            DestroyWindow(kid[2]);
        break;
    case WM_NCCALCSIZE: ev(h, "c"); break;
    case WM_MOVE: ev(h, "m"); break;
    case WM_SIZE:
        ev(h, "s");
        if (mode == 4 && h == kid[1]) {     /* its own children, from inside the outer batch */
            HDWP d = BeginDeferWindowPos(2);
            for (int i = 0; i < 2; i++)
                d = DeferWindowPos(d, sub[i], NULL, 2, 2 + i * 14, LOWORD(lp) - 4, 12, PLACE);
            puts_(d && EndDeferWindowPos(d) ? " )" : " nested?");
        }
        break;
    case WM_CHILDACTIVATE: ev(h, "a"); break;
    case WM_SHOWWINDOW: ev(h, wp ? "w1" : "w0"); break;
    case WM_ACTIVATE: ev(h, LOWORD(wp) ? "A1" : "A0"); break;
    case WM_ERASEBKGND:
        erases += h == par;
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (h != par) {
            GetClientRect(h, &r);
            FillRect(dc, &r, GetStockObject(GRAY_BRUSH));
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND make(HWND p, DWORD style, int x, int y, int cx, int cy)
{
    HWND h = CreateWindowExA(0, "GuiDefer", "defer", style, x, y, cx, cy, p, NULL, GetModuleHandleA(NULL), NULL);
    if (!h)
        fail(246, "a window for DeferWindowPos");
    return h;
}

/* four children in a row of a window of 400 x 100 */
static void setup(void)
{
    mode = 0;
    kid[0] = kid[1] = kid[2] = kid[3] = sub[0] = sub[1] = other = NULL;
    par = make(NULL, WS_POPUP | WS_CLIPCHILDREN, 100, 100, 400, 100);
    for (int i = 0; i < 4; i++)
        kid[i] = make(par, WS_CHILD | WS_VISIBLE | WS_BORDER, i * 100, 10, 60, 40);
    for (int i = 0; i < 2; i++)
        sub[i] = make(kid[1], WS_CHILD | WS_VISIBLE, 2, 2 + i * 10, 20, 8);
    ShowWindow(par, SW_SHOWNA);
    pump();
    UpdateWindow(par);
    nseq = erases = 0;
    seq[0] = 0;
}

static void order(void)
{
    puts_(" z");
    for (HWND h = GetWindow(par, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        char b[2] = { name(h), 0 };
        puts_(b);
    }
}

/* everything is painted now: grey children on a white parent, nothing left
 * of where they were */
static void look(const char *what)
{
    HDC dc = GetDC(NULL);
    RECT p, r;
    int n = 0;
    GetWindowRect(par, &p);
    for (int y = 3; y < 100; y += 6)
        for (int x = 3; x < 400; x += 9) {
            POINT q = { x, y };
            HWND h = ChildWindowFromPointEx(par, q, CWP_SKIPINVISIBLE), top;
            POINT at = { p.left + x, p.top + y };
            for (top = WindowFromPoint(at); top && GetParent(top); top = GetParent(top)) ;
            if (top != par)
                continue;               /* covered: Windows 98's desktop is still starting */
            COLORREF want = RGB(255, 255, 255);
            if (h && h != par) {
                GetWindowRect(h, &r);
                InflateRect(&r, -1, -1);
                q.x += p.left;
                q.y += p.top;
                if (!PtInRect(&r, q))
                    continue;           /* its border */
                want = RGB(128, 128, 128);
            }
            COLORREF c = GetPixel(dc, p.left + x, p.top + y);
            if (c != want) {
                char b[160];
                wsprintfA(b, "defer %s: pixel %d,%d is %06lX, not %06lX", what, x, y, c, want);
                fail(247, b);
            }
            n++;
        }
    ReleaseDC(NULL, dc);
#ifndef DEFER_MAIN
    if (n < 100)
        fail(247, "defer: the window is covered");
#endif
}

static void done(const char *what, const char *want)
{
    char b[800];
    wsprintfA(b, "defer %s:%s", what, seq);
    if (!same(seq, want))
        fail(246, b);
#ifdef DEFER_MAIN
    note(b);
#endif
    mode = 0;
    pump();
    look(what);
    if (other)
        DestroyWindow(other);
    DestroyWindow(par);
    pump();
}

static HDWP at(HDWP d, int i, HWND after, int x, int y, int cx, int cy, UINT f)
{
    d = DeferWindowPos(d, kid[i], after, x, y, cx, cy, f);
    puts_(d ? " |" : " 0");
    return d;
}

static void end(HDWP d)
{
    puts_(EndDeferWindowPos(d) ? " ]" : " ]0");
}

void test_defer(void)
{
    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)GetStockObject(WHITE_BRUSH), NULL, "GuiDefer" };
    if (!RegisterClassA(&wc))
        fail(246, "register the class of DeferWindowPos");
    HDWP d;
    RECT r;
    char b[80];

    setup();                            /* sizes and places */
    d = BeginDeferWindowPos(4);
    for (int i = 0; i < 4; i++)
        d = at(d, i, NULL, i * 100 + 4, 14, 50, 36, PLACE);
    GetWindowRect(kid[0], &r);
    puts_(r.left == 100 ? " still" : " moved");
    end(d);
    done("size",
         " | | | | still 0g 0c 1g 1c 2g 2c 3g 3c 0d14 0m 0s 1d14 1m 1s 2d14 2m 2s 3d14 3m 3s ]");

    setup();                            /* one by one */
    for (int i = 0; i < 4; i++) {
        SetWindowPos(kid[i], NULL, i * 100 + 4, 14, 50, 36, PLACE);
        puts_(" |");
    }
    done("each",
         " 0g 0c 0d14 0m 0s | 1g 1c 1d14 1m 1s | 2g 2c 2d14 2m 2s | 3g 3c 3d14 3m 3s |");

    setup();                            /* only moved, one onto another's old place */
    d = BeginDeferWindowPos(1);
    for (int i = 0; i < 3; i++)
        d = at(d, i, NULL, i * 100 + 100, 10, 0, 0, PLACE | SWP_NOSIZE);
    d = at(d, 3, NULL, 0, 10, 0, 0, PLACE | SWP_NOSIZE);
    end(d);
    done("move",
         " | | | | 0g 1g 2g 3g 0d815 0m 1d815 1m 2d815 2m 3d815 3m ]");

    setup();                            /* nothing changes; no redraw */
    d = BeginDeferWindowPos(4);
    d = at(d, 0, NULL, 0, 10, 60, 40, PLACE);
    d = at(d, 1, NULL, 104, 10, 60, 40, PLACE | SWP_NOREDRAW);
    d = at(d, 2, NULL, 204, 10, 60, 40, PLACE | SWP_NOSENDCHANGING);
    end(d);
    InvalidateRect(par, NULL, TRUE);
    RedrawWindow(kid[1], NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    done("flags",
         " | | | 0g 1g 1d81D 1m 2dC15 2m ]");

    setup();                            /* order, hide, show */
    ShowWindow(kid[3], SW_HIDE);
    pump();
    nseq = 0;
    order();
    d = BeginDeferWindowPos(4);
    d = at(d, 0, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    d = at(d, 1, kid[0], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    d = at(d, 2, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | PLACE | SWP_HIDEWINDOW);
    d = at(d, 3, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    end(d);
    order();
    done("order",
         " z0123 | | | | 0g 1g 2g 3g 2d1897 3d1857 ] z0123");

    setup();                            /* without SWP_NOACTIVATE */
    d = BeginDeferWindowPos(2);
    d = at(d, 0, NULL, 4, 10, 60, 40, SWP_NOZORDER);
    d = at(d, 1, NULL, 104, 10, 60, 40, SWP_NOZORDER);
    end(d);
    done("activate",
         " | | 0g 1g 0a 0d805 0m 1d805 1m ]");

    setup();                            /* one window twice */
    d = BeginDeferWindowPos(2);
    d = at(d, 0, NULL, 10, 20, 0, 0, PLACE | SWP_NOSIZE);
    d = at(d, 1, NULL, 104, 10, 60, 40, PLACE);
    d = at(d, 0, NULL, 0, 0, 30, 30, PLACE | SWP_NOMOVE);
    end(d);
    GetWindowRect(kid[0], &r);
    wsprintfA(b, " %d,%d,%d,%d", r.left - 100, r.top - 100, r.right - r.left, r.bottom - r.top);
    puts_(b);
    done("twice",
         " | | | 0g 1g 0g 0c 0d815 0m 1d815 1m 0d1016 0s ] 0,10,30,30");

    setup();                            /* WM_WINDOWPOSCHANGING changes the place */
    mode = 1;
    d = BeginDeferWindowPos(2);
    d = at(d, 0, NULL, 4, 10, 60, 40, PLACE);
    d = at(d, 1, NULL, 104, 10, 60, 40, PLACE);
    end(d);
    GetWindowRect(kid[1], &r);
    wsprintfA(b, " %d", r.left - 100);
    puts_(b);
    done("changing",
         " | | 0g 1g 0d815 0m 1d815 1m ] 111");

    for (int m = 2; m <= 3; m++) {      /* a window goes away in the middle */
        setup();
        d = BeginDeferWindowPos(4);
        mode = m;
        for (int i = 0; i < 4; i++)
            d = at(d, i, NULL, i * 100 + 4, 10, 60, 40, PLACE);
        end(d);
        done(m == 2 ? "gone early" : "gone late", m == 2 ?
         " | | | | 0g 1g 2w0 2g 2d1897 3g 0d815 0m 1d815 1m 3d815 3m ]" :
         " | | | | 0g 1g 2g 3g 0d815 0m 1d815 2w0 2g 2d1897 1m 3d815 3m ]");
    }

    setup();                            /* before EndDeferWindowPos */
    d = BeginDeferWindowPos(4);
    for (int i = 0; i < 4; i++)
        d = at(d, i, NULL, i * 100 + 4, 10, 60, 40, PLACE);
    DestroyWindow(kid[2]);
    end(d);
    done("gone before",
         " | | | | 2w0 2g 2d1897 0g 1g 3g 0d815 0m 1d815 1m 3d815 3m ]");

    setup();                            /* children placed from the parent's WM_SIZE */
    mode = 4;
    d = BeginDeferWindowPos(3);
    for (int i = 0; i < 3; i++)
        d = at(d, i, NULL, i * 100 + 4, 14, 50, 36, PLACE);
    end(d);
    done("nested",
         " | | | 0g 0c 1g 1c 2g 2c 0d14 0m 0s 1d14 1m 1s xg xc yg yc xd1016 xs yd14 ym ys ) 2d14 2m 2s ]");

    setup();                            /* the order changes */
    d = BeginDeferWindowPos(3);
    d = at(d, 0, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    d = at(d, 1, kid[3], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    d = at(d, 3, HWND_TOP, 304, 10, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    end(d);
    order();
    done("raise",
         " | | | 0g 1g 3g 0d1813 1d1813 3d811 3m ] z3210");

    setup();                            /* the same, one by one */
    SetWindowPos(kid[0], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(kid[1], kid[3], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(kid[3], HWND_TOP, 304, 10, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    puts_(" |");
    SetWindowPos(kid[3], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(kid[1], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(kid[2], kid[3], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    order();
    done("raise each",
         " 0g 0d1813 1g 1d1813 3g 3d811 3m | 3g 1g 1d1813 2g z3201");

    for (int m = 0; m < 5; m++) {       /* top-level windows, children of two parents */
        setup();
        other = make(NULL, WS_POPUP | (m == 4 ? 0 : WS_VISIBLE), 100, 300, 50, 50);
        pump();
        nseq = 0;
        d = BeginDeferWindowPos(1);
        if (m == 0 || m == 3) {
            d = DeferWindowPos(d, m ? kid[0] : other, NULL, 10, 40, 40, 40, PLACE);
            puts_(d ? " |" : " 0");
        }
        if (m == 1 || m == 3) {
            d = DeferWindowPos(d, sub[0], NULL, 4, 4, 20, 8, PLACE);
            puts_(d ? " |" : " 0");
        }
        if (m == 4)                     /* both are shown and may be activated */
            ShowWindow(par, SW_HIDE), pump(), nseq = 0, mode = 5;
        UINT f = m == 4 ? SWP_NOZORDER | SWP_SHOWWINDOW : PLACE;
        if (m == 0 || m == 2 || m == 4) {
            d = DeferWindowPos(d, par, NULL, 105, 105, 400, 100, f);
            puts_(d ? " |" : " 0");
        }
        if (m == 1 || m == 2 || m == 4) {
            d = DeferWindowPos(d, m == 1 ? kid[2] : other, NULL, 105, 310, 40, 40, f);
            puts_(d ? " |" : " 0");
        }
        end(d);
        HWND l[5] = { par, other, kid[0], kid[2], sub[0] };
        for (int i = 0; i < 5; i++) {
            GetWindowRect(l[i], &r);
            wsprintfA(b, " %c=%d,%d", name(l[i]), r.left, r.top);
            puts_(b);
        }
        static const char *const want[5] = {
            " | | Og Oc Pg Od14 Om Os Pd815 Pm ] P=105,105 O=10,40 0=105,115 2=305,115 x=208,118",
            " | | ] P=100,100 O=100,300 0=100,110 2=300,110 x=203,113",
            " | | Pg Og Oc Pd815 Pm Od14 Om Os ] P=105,105 O=105,310 0=105,115 2=305,115 x=208,118",
            " | | ] P=100,100 O=100,300 0=100,110 2=300,110 x=203,113",
            " | | Pg Og Oc Pg Pd1803 PA1 Pd845 Pm Od44 Om Os ] P=105,105 O=105,310 0=105,115 2=305,115 x=208,118"
        };
        wsprintfA(b, "parents %d", m);
        done(b, want[m]);
    }

    setup();                            /* a hundred: their parent is erased once, not once for each */
    HWND lot[100];
    for (int i = 0; i < 100; i++)
        lot[i] = make(par, WS_CHILD | WS_VISIBLE, i % 20 * 20, 50 + i / 20 * 10, 16, 8);
    pump();
    erases = 0;
    d = BeginDeferWindowPos(1);
    for (int i = 0; i < 100; i++)
        d = DeferWindowPos(d, lot[i], NULL, i % 20 * 20 + 3, 51 + i / 20 * 10, 14, 8, PLACE);
    BOOL ok = EndDeferWindowPos(d);
    int n = 0;
    for (int i = 0; i < 100; i++) {
        GetWindowRect(lot[i], &r);
        n += r.left == 103 + i % 20 * 20 && r.top == 151 + i / 20 * 10 && r.right - r.left == 14;
    }
    wsprintfA(b, "defer: 100 children: %d, %d placed, the parent erased %d times", ok, n, erases);
    if (!ok || n != 100 || erases != 1)
        fail(248, b);
    note(b);
    nseq = 0;
    seq[0] = 0;
    done("many", "");

    setup();                            /* wrong handles */
    d = BeginDeferWindowPos(2);
    d = at(d, 0, NULL, 4, 10, 60, 40, PLACE);
    DestroyWindow(kid[3]);
    SetLastError(0);
    HDWP e = DeferWindowPos(d, kid[3], NULL, 4, 10, 60, 40, PLACE);
    wsprintfA(b, " bad:%d,%lu", e != NULL, GetLastError());
    puts_(b);
    SetLastError(0);
    if (!e) {
        BOOL ok = EndDeferWindowPos(d);
        wsprintfA(b, " end:%d,%lu", ok, GetLastError());
        puts_(b);
    } else
        end(e);
    SetLastError(0);
    e = DeferWindowPos(NULL, kid[0], NULL, 8, 10, 60, 40, PLACE);
    wsprintfA(b, " null:%d,%lu", e != NULL, GetLastError());
    puts_(b);
    SetLastError(0);
    ok = EndDeferWindowPos(NULL);
    wsprintfA(b, " end:%d,%lu", ok, GetLastError());
    puts_(b);
    SetLastError(0);
    d = BeginDeferWindowPos(-1);
    wsprintfA(b, " -1:%d,%lu", d != NULL, GetLastError());
    puts_(b);
    SetLastError(0);
    d = BeginDeferWindowPos(0);
    wsprintfA(b, " 0:%d,%lu", d != NULL, GetLastError());
    puts_(b);
    ok = EndDeferWindowPos(d);
    wsprintfA(b, " end:%d", ok);
    puts_(b);
    SetLastError(0);
    ok = EndDeferWindowPos(d);
    wsprintfA(b, " again:%d,%lu", ok, GetLastError());
    puts_(b);
    done("wrong",
         " | 3w0 3g 3d1897 bad:0,0 end:0,0 null:0,0 end:0,0 -1:1,0 0:1,0 end:1 again:0,0");
    UnregisterClassA("GuiDefer", wc.hInstance);
}

#ifdef DEFER_MAIN
static void say(const char *a, const char *b)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
    if (b)
        say(b, NULL);
}
int same(const char *a, const char *b) { return !lstrcmpA(a, b); }
void note(const char *what) { say("DEFERTST: ", what); say("\r\n", NULL); }
void fail(int n, const char *what)
{
    say("DEFERTST: FAIL: ", what);
    say("\r\n", NULL);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}
void WINAPI start(void)
{
    for (DWORD t = GetTickCount(); GetTickCount() - t < 4000; Sleep(10))
        pump();                     /* the desktop has settled */
    test_defer();
    note("PASS");
    ExitProcess(0);
}
#endif
