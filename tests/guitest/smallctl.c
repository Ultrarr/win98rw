/* SPDX-License-Identifier: GPL-2.0-or-later
 * The small controls of COMCTL32 (progress bar, up-down control, trackbar,
 * header) and three calls of USER32: what the messages answer, the order of
 * the messages that the control, its buddy and its parent get, the sizes.
 * Every case makes a record. GUITEST compares a checksum of the records of a
 * group with the one of Windows 98 SE. SMALLCTL.EXE (ALONE) is only this, for
 * Windows 98 too, where GUITEST does not load, and prints the records:
 *   c: the control got it, b: its buddy, p: its parent; a dot for each call it is inside of */
#include "guitest.h"
#include <commctrl.h>
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 302
#include "records.h"

#define PAINTED \
    { 'P', COLOR_BTNFACE, RGB(192, 192, 192) },   { 'U', COLOR_BTNHIGHLIGHT, 0 }, \
    { 'Q', COLOR_BTNSHADOW, RGB(0, 128, 0) },     { 'V', COLOR_3DDKSHADOW, RGB(128, 0, 128) }, \
    { 'L', COLOR_3DLIGHT, RGB(128, 0, 0) },       { 'S', COLOR_BTNTEXT, RGB(255, 0, 0) }, \
    { 'B', COLOR_SCROLLBAR, 0 },                  { 'W', COLOR_WINDOW, RGB(192, 220, 192) }, \
    { 'F', COLOR_WINDOWFRAME, RGB(166, 202, 240) }, { 'H', COLOR_HIGHLIGHT, RGB(0, 0, 255) }
#include "pictures.h"

static HWND par, ctl, bud;
static HWND (WINAPI *make_updown)(DWORD, int, int, int, int, HWND, int, HINSTANCE, HWND, int, int, int);
static int logging, depth;

static VOID CALLBACK on_event(HWINEVENTHOOK k, DWORD e, HWND h, LONG obj, LONG child, DWORD tid, DWORD ms)
{
    (void)k, (void)tid, (void)ms;
    if (logging && obj == OBJID_CLIENT && (h == ctl || !ctl))
        P2(" [%x %d]", e, child);
}

/* messages that say nothing about the control, or that only the mouse decides */
static int quiet(UINT m)
{
    return m == WM_NCHITTEST || m == WM_SETCURSOR || m == WM_MOUSEMOVE || m == WM_GETICON || m == WM_TIMER || m == 0x281 || m == 0x282;
}
static void message(char who, UINT m, WPARAM wp, LPARAM lp)
{
    if (!logging || quiet(m))
        return;
    char t[16];
    int n = 0;
    t[n++] = ' ';
    for (int i = 0; i < depth && n < 10; i++)
        t[n++] = '.';
    t[n++] = who;
    t[n] = 0;
    put(t);
    if (m == WM_NOTIFY)
        P1("<%d>", -(int)((NMHDR *)lp)->code);
    else if (m == WM_SIZE || m == WM_COMMAND || m == WM_HSCROLL || m == WM_VSCROLL || m == WM_NCCALCSIZE || m == WM_SHOWWINDOW)
        P2("%x(%x)", m, m == WM_COMMAND ? HIWORD(wp) : wp);
    else if (m == WM_WINDOWPOSCHANGING || m == WM_WINDOWPOSCHANGED)
        P2("%x(%x)", m, ((WINDOWPOS *)lp)->flags);
    else
        P1("%x", m);
}

/* a class of ours around one of theirs, so that nothing is missed */
static struct { const char *of, *name; WNDPROC old; } around[] = {
    { "msctls_progress32", "SmallProgress", NULL }, { "msctls_updown32", "SmallUpDown", NULL }, { "msctls_trackbar32", "SmallTrack", NULL },
    { "SysHeader32", "SmallHeader", NULL }, { "Edit", "SmallEdit", NULL },
};
#define NAROUND ((int)(sizeof around / sizeof *around))
static LRESULT through(int i, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    message(i == 4 ? 'b' : 'c', m, wp, lp);
    depth++;
    LRESULT r = CallWindowProcA(around[i].old, h, m, wp, lp);
    depth--;
    return r;
}
static LRESULT CALLBACK p0(HWND h, UINT m, WPARAM wp, LPARAM lp) { return through(0, h, m, wp, lp); }
static LRESULT CALLBACK p1(HWND h, UINT m, WPARAM wp, LPARAM lp) { return through(1, h, m, wp, lp); }
static LRESULT CALLBACK p2(HWND h, UINT m, WPARAM wp, LPARAM lp) { return through(2, h, m, wp, lp); }
static LRESULT CALLBACK p3(HWND h, UINT m, WPARAM wp, LPARAM lp) { return through(3, h, m, wp, lp); }
static LRESULT CALLBACK p4(HWND h, UINT m, WPARAM wp, LPARAM lp) { return through(4, h, m, wp, lp); }
static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m != WM_PAINT && m != WM_ERASEBKGND)
        message('p', m, wp, lp);
    depth++;
    LRESULT r = DefWindowProcA(h, m, wp, lp);
    depth--;
    return r;
}

#define S(m, w, l) SendMessageA(ctl, m, (WPARAM)(w), (LPARAM)(l))
#define T(name, ...) do { put(name); put(":"); logging = 1; __VA_ARGS__; logging = 0; end_rec(); } while (0)
/* a message and its answer */
#define SAY(name, m, w, l) T(name, P1(" =%d", S(m, w, l)))
static void size_of(HWND h)
{
    RECT r;
    GetWindowRect(h, &r);
    MapWindowPoints(NULL, par, (POINT *)&r, 2);
    put_rect(&r);
}
static void end(void)
{
    if (ctl)
        DestroyWindow(ctl);
    ctl = NULL;
    if (bud)
        DestroyWindow(bud);
    bud = NULL;
    pump();
}
static HWND make(int cls, DWORD style, int x, int y, int cx, int cy)
{
    return CreateWindowExA(0, around[cls].name, "", WS_CHILD | (cls == 1 ? 0 : WS_VISIBLE) | style, x, y, cx, cy, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
}

/* ---------------------------------------------------------------- USER32 */

static void rects(void)
{
    static const RECT a = { 10, 10, 50, 50 };
    static const RECT b[] = {
        { 0, 0, 5, 5 }, { 20, 20, 30, 30 }, { 10, 10, 50, 50 }, { 0, 0, 90, 90 }, { 30, 10, 50, 50 }, { 30, 0, 70, 60 }, { 0, 0, 30, 60 },
        { 0, 0, 60, 30 }, { 0, 30, 60, 60 }, { 20, 10, 30, 50 }, { 30, 20, 60, 60 }, { 30, 30, 30, 50 }, { 50, 10, 60, 50 }, { 40, 50, 10, 10 },
    };
    for (int i = 0; i < (int)(sizeof b / sizeof *b); i++)
        for (int k = 0; k < 6; k++) {
            RECT x = a, y = b[i], z = { 1, 2, 3, 4 };
            if (k >= 3) {
                x = b[i];
                y = a;
            }
            RECT *d = k % 3 == 0 ? &z : k % 3 == 1 ? &x : &y;
            P2("subtract %d %d", i, k);
            P1(" =%d ", SubtractRect(d, &x, &y));
            put_rect(d);
            end_rec();
        }
    HDC dc = GetDC(NULL), m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, 16, 16);
    HGDIOBJ old = SelectObject(m, bm);
    HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
    const HBRUSH with[] = { NULL, (HBRUSH)0xDEAD, (HBRUSH)(COLOR_WINDOWTEXT + 1), GetStockObject(NULL_BRUSH), GetStockObject(BLACK_BRUSH), (HBRUSH)GetStockObject(BLACK_PEN), (HBRUSH)30, (HBRUSH)60 };
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 2; k++) {
            RECT r = { 2, 2, 9, 9 };
            PatBlt(m, 0, 0, 16, 16, WHITENESS);
            HGDIOBJ was = SelectObject(m, red);
            SetLastError(99);
            int v = k ? FrameRect(m, &r, with[i]) : FillRect(m, &r, with[i]);
            int still = SelectObject(m, was) == red;
            P4(k ? "frame, brush %d: %d, selected as before %d" : "fill, brush %d: %d, selected as before %d", i, v != 0, still, 0);
            P2(" at the edge %06x, inside %06x", GetPixel(m, 2, 2), GetPixel(m, 5, 5));
            end_rec();
        }
    SelectObject(m, old);
    DeleteObject(bm);
    DeleteObject(red);
    DeleteDC(m);
    ReleaseDC(NULL, dc);
}

/* ---------------------------------------------------------------- progress bar */

static void bar_state(void)
{
    PBRANGE r;
    P1(" at %d", S(PBM_GETPOS, 0, 0));
    S(PBM_GETRANGE, 0, &r);
    P2(" of %d..%d", r.iLow, r.iHigh);
}
#define B(name, m, w, l) do { put(name); put(":"); logging = 1; P1(" =%d", S(m, w, l)); logging = 0; bar_state(); end_rec(); } while (0)
static void progress(void)
{
    static const struct { int lo, hi, step; } r[] = {
        { 0, 100, 10 }, { 3, 15, 5 }, { 3, 15, -5 }, { 3, 15, 50 }, { -15, 15, 5 }, { -3, -2, -5 }, { 0, 0, 1 }, { 5, 5, -1 }, { 10, 5, 2 }, { 10, 5, -2 },
        { 10, 5, 7 }, { 10, -5, 4 }, { 100, 0, 30 }, { 0, 70000, 40000 }, { 0, 3, 0 },
    };
    T("made", ctl = make(0, 0, 10, 10, 100, 20));
    end();
    for (int i = 0; i < (int)(sizeof r / sizeof *r); i++) {
        ctl = make(0, 0, 10, 10, 100, 20);
        P4("range %d..%d step %d", r[i].lo, r[i].hi, r[i].step, 0);
        end_rec();
        B("position before", PBM_SETPOS, 50, 0);
        B("range", PBM_SETRANGE32, r[i].lo, r[i].hi);
        B("step size", PBM_SETSTEP, r[i].step, 0);
        B("low", PBM_SETPOS, r[i].lo, 0);
        for (int k = 0; k < 7; k++)
            B("step", PBM_STEPIT, 0, 0);
        B("high", PBM_SETPOS, r[i].hi, 0);
        B("step", PBM_STEPIT, 0, 0);
        B("past high", PBM_SETPOS, r[i].hi + 3, 0);
        B("below low", PBM_SETPOS, r[i].lo - 3, 0);
        B("delta", PBM_DELTAPOS, 4, 0);
        B("delta back", PBM_DELTAPOS, -9, 0);
        B("delta far", PBM_DELTAPOS, 200, 0);
        B("step", PBM_STEPIT, 0, 0);
        B("the same range", PBM_SETRANGE32, r[i].lo, r[i].hi);
        B("short range", PBM_SETRANGE, 0, MAKELPARAM(20, 60));
        B("short range, turned", PBM_SETRANGE, 0, MAKELPARAM(60, 20));
        B("short range, negative", PBM_SETRANGE, 0, MAKELPARAM(-20, 20));
        B("position in it", PBM_SETPOS, 30, 0);
        B("range below", PBM_SETRANGE32, 0, 10);
        end();
    }
}

/* ---------------------------------------------------------------- up-down control */

static void buddy(const char *text)
{
    bud = CreateWindowExA(WS_EX_CLIENTEDGE, "SmallEdit", text, WS_CHILD | WS_VISIBLE | WS_BORDER, 20, 20, 90, 24, par, (HMENU)78, GetModuleHandleA(NULL), NULL);
}
static void updown(DWORD style, int lo, int hi)
{
    ctl = make_updown(WS_CHILD | WS_VISIBLE | style, 5, 5, 16, 30, par, 77, GetModuleHandleA(NULL), bud, hi, lo, 5);
}
static void where(void)
{
    int bad = 7;
    char t[32] = "";
    P1(" 32 at %d", S(UDM_GETPOS32, 0, &bad));
    P1(" bad %d", bad);
    P2(" 16 %d bad %d", (short)LOWORD(S(UDM_GETPOS, 0, 0)), HIWORD(S(UDM_GETPOS, 0, 0)));
    GetWindowTextA(bud, t, sizeof t);
    put(" '"); put(t); put("'");
}
#define U(name, ...) do { put(name); put(":"); __VA_ARGS__; where(); end_rec(); } while (0)
static void numbers(void)
{
    static const char *const text[] = {
        "50", "7", "0", "", " ", "abc", "-3", "+3", " 12", "12 ", "12abc", "1,234", "12,34", ",12", "1 2", "0x1F", "1F", "0x", "-0x5", "99", "100", "101", "1000",
        "3000000000", "4294967297", "- 5", "--5", "007", "1.5", "12\t", "0X1f", "$10",
    };
    static const struct { int lo, hi; } r[] = { { 0, 100 }, { 100, 0 }, { 40, 1 }, { 1, 40 }, { -50, 50 }, { 0, 5000 } };
    for (int base = 10; base <= 16; base += 6)
        for (int k = 0; k < 6; k++)
            for (int i = 0; i < (int)(sizeof text / sizeof *text); i++) {
                buddy("");
                updown(UDS_SETBUDDYINT | UDS_ALIGNRIGHT, r[k].lo, r[k].hi);
                P4("base %d, %d..%d ", base, r[k].lo, r[k].hi, 0);
                put("'"); put(text[i]); put("'");
                S(UDM_SETBASE, base, 0);
                SetWindowTextA(bud, text[i]);
                where();
                SetWindowTextA(bud, text[i]);
                P1(" set 20 =%d", S(UDM_SETPOS32, 0, 20));
                where();
                SetWindowTextA(bud, text[i]);
                P1(" set =%d", S(UDM_SETPOS, 0, MAKELPARAM(300, 0)));
                where();
                end_rec();
                end();
            }
    /* ranges that leave the position outside */
    for (int with = 0; with < 2; with++) {
        buddy("50");
        updown(with ? UDS_SETBUDDYINT : 0, 0, 100);
        U("start");
        U("range 1..40", S(UDM_SETRANGE, 0, MAKELPARAM(40, 1)));
        U("range 40..1", S(UDM_SETRANGE, 0, MAKELPARAM(1, 40)));
        U("set 0", P1(" =%x", S(UDM_SETPOS, 0, 0)));
        U("set 50", P1(" =%x", S(UDM_SETPOS, 0, MAKELPARAM(50, 0))));
        U("range 60..70", S(UDM_SETRANGE32, 60, 70));
        U("set 65", P1(" =%d", S(UDM_SETPOS32, 0, 65)));
        U("text 12", SetWindowTextA(bud, "12"));
        U("base 16", P1(" =%d", S(UDM_SETBASE, 16, 0)));
        U("base 3", P1(" =%d", S(UDM_SETBASE, 3, 0)));
        U("base 10", P1(" =%d", S(UDM_SETBASE, 10, 0)));
        U("range 0..100000", S(UDM_SETRANGE32, 0, 100000));
        U("set 70000", P1(" =%d", S(UDM_SETPOS32, 0, 70000)));
        U("16 range", P1(" =%x", S(UDM_GETRANGE, 0, 0)));
        U("16 set 3", P1(" =%x", S(UDM_SETPOS, 0, MAKELPARAM(3, 0))));
        U("range 5..5", S(UDM_SETRANGE32, 5, 5));
        U("no buddy", S(UDM_SETBUDDY, 0, 0));
        end();
    }
    /* the first write after a buddy came, and what counts as the same number */
    for (int first = 0; first < 5; first++) {
        buddy("30");
        ctl = make(1, WS_VISIBLE | UDS_SETBUDDYINT, 5, 5, 20, 30);
        S(UDM_SETRANGE, 0, MAKELPARAM(100, 0));
        SAY("buddy", UDM_SETBUDDY, bud, 0);
        if (first == 1)
            SAY("which 32", UDM_GETPOS32, 0, 0);
        if (first == 2)
            SAY("which", UDM_GETPOS, 0, 0);
        if (first == 3)
            SAY("base", UDM_SETBASE, 16, 0);
        SAY("set 30", UDM_SETPOS32, 0, 30);
        SetWindowTextA(bud, "030");
        SAY("30 over 030", UDM_SETPOS32, 0, 30);
        T("then", where());
        SetWindowTextA(bud, "abc");
        SAY("30 over abc", UDM_SETPOS32, 0, 30);
        T("then", where());
        SetWindowTextA(bud, "40");
        SAY("30 over 40", UDM_SETPOS32, 0, 30);
        SetWindowTextA(bud, "44");
        SAY("which", UDM_GETPOS32, 0, 0);
        SetWindowTextA(bud, "abc");
        SAY("which", UDM_GETPOS32, 0, 0);
        HWND old = bud;
        buddy("66");
        T("another buddy", P1(" =%d", (HWND)S(UDM_SETBUDDY, bud, 0) == old));
        if (first < 4)
            SAY("which", UDM_GETPOS32, 0, 0);
        SAY("set 70", UDM_SETPOS32, 0, 70);
        S(UDM_SETBUDDY, 0, 0);
        SAY("set 71, none", UDM_SETPOS32, 0, 71);
        SAY("buddy again", UDM_SETBUDDY, bud, 0);
        SAY("set 72", UDM_SETPOS32, 0, 72);
        DestroyWindow(old);
        end();
    }
    /* the step of an arrow */
    buddy("7");
    updown(UDS_SETBUDDYINT, 0, 100);
    SetWindowTextA(bud, "x");
    SAY("press", WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 4));
    SAY("release", WM_LBUTTONUP, 0, MAKELPARAM(4, 4));
    SetWindowTextA(bud, "0020");
    SAY("press", WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 4));
    SAY("release", WM_LBUTTONUP, 0, MAKELPARAM(4, 4));
    T("then", where());
    end();
    /* who gets the focus */
    static const char *const cls[] = { "Edit", "Button", "Static", "ListBox", "ComboBox", "SmallEdit" };
    for (int i = 0; i < 6; i++) {
        SetFocus(par);
        bud = CreateWindowExA(0, cls[i], "12", WS_CHILD | WS_VISIBLE | WS_BORDER, 20, 20, 90, 24, par, (HMENU)78, GetModuleHandleA(NULL), NULL);
        if (i == 3)
            for (int k = 0; k < 20; k++)
                S(LB_ADDSTRING, 0, "x"), SendMessageA(bud, LB_ADDSTRING, 0, (LPARAM)"line");
        ctl = make(1, WS_VISIBLE | UDS_SETBUDDYINT, 5, 5, 20, 30);
        S(UDM_SETRANGE32, 0, 15);
        S(UDM_SETBUDDY, bud, 0);
        put(cls[i]);
        P1(" at first %d", S(UDM_GETPOS32, 0, 0));
        S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 4));
        P2(" focus of buddy %d, of parent %d", GetFocus() == bud, GetFocus() == par);
        S(WM_LBUTTONUP, 0, MAKELPARAM(4, 4));
        P1(" now %d", S(UDM_GETPOS32, 0, 0));
        char t[32] = "";
        GetWindowTextA(bud, t, sizeof t);
        put(" '"); put(t); put("'");
        P1(" chosen %d", i == 3 ? SendMessageA(bud, LB_GETCURSEL, 0, 0) : 0);
        end_rec();
        end();
    }
}
static void buddies(void)
{
    static const DWORD st[] = {
        0, UDS_ALIGNRIGHT, UDS_ALIGNLEFT, UDS_SETBUDDYINT, UDS_ALIGNRIGHT | UDS_SETBUDDYINT | UDS_ARROWKEYS, UDS_HORZ, UDS_HORZ | UDS_ALIGNRIGHT,
        UDS_AUTOBUDDY, UDS_AUTOBUDDY | UDS_ALIGNRIGHT | UDS_SETBUDDYINT, UDS_ARROWKEYS, WS_BORDER | UDS_ALIGNRIGHT, WS_TABSTOP | UDS_ALIGNLEFT,
    };
    for (int i = 0; i < 12; i++) {
        P1("style %x", st[i]);
        end_rec();
        buddy("50");
        if ((st[i] & (UDS_AUTOBUDDY | UDS_ALIGNRIGHT)) == (UDS_AUTOBUDDY | UDS_ALIGNRIGHT))
            ctl = make(1, WS_VISIBLE | st[i], 5, 5, 20, 30);        /* shown there while it is made */
        else
            T("made", ctl = make(1, WS_VISIBLE | st[i], 5, 5, 20, 30));
        T("sizes", size_of(ctl); size_of(bud); P1(" buddy %d", (HWND)S(UDM_GETBUDDY, 0, 0) == bud));
        T("range", S(UDM_SETRANGE, 0, MAKELPARAM(100, 0)));
        T("buddy", P1(" =%d", (HWND)S(UDM_SETBUDDY, bud, 0) == bud));
        T("sizes", size_of(ctl); size_of(bud));
        T("the same buddy", P1(" =%d", (HWND)S(UDM_SETBUDDY, bud, 0) == bud));
        T("sizes", size_of(ctl); size_of(bud));
        SAY("position 50", UDM_SETPOS, 0, 50);
        SAY("position 50 again", UDM_SETPOS32, 0, 50);
        SAY("position 60", UDM_SETPOS, 0, 60);
        SAY("position 200", UDM_SETPOS, 0, 200);
        SAY("which", UDM_GETPOS, 0, 0);
        SAY("which 32", UDM_GETPOS32, 0, 0);
        SAY("base", UDM_SETBASE, 16, 0);
        SAY("the same base", UDM_SETBASE, 16, 0);
        SAY("range again", UDM_SETRANGE, 0, MAKELPARAM(50, 0));
        SAY("range 32", UDM_SETRANGE32, 0, 5);
        T("off", EnableWindow(ctl, FALSE));
        T("on", EnableWindow(ctl, TRUE));
        T("drawn", RedrawWindow(ctl, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW));
        T("buddy moves", MoveWindow(bud, 40, 40, 60, 20, TRUE); size_of(ctl));
        T("buddy is hidden", ShowWindow(bud, SW_HIDE); P1(" seen %d", IsWindowVisible(ctl)));
        T("buddy is off", EnableWindow(bud, FALSE); P1(" on %d", IsWindowEnabled(ctl)));
        T("no buddy", P1(" =%d", (HWND)S(UDM_SETBUDDY, 0, 0) == bud); size_of(ctl); size_of(bud));
        T("no window", P1(" =%d", S(UDM_SETBUDDY, 0x1234, 0) != 0); P1(" %x", S(UDM_GETBUDDY, 0, 0)));
        T("destroyed", DestroyWindow(ctl));
        ctl = NULL;
        end();
    }
}

/* UDS_HORZ given or taken away after the control was made */
static void turned(void)
{
    for (int i = 0; i < 4; i++) {
        DWORD st = WS_CHILD | WS_VISIBLE | (i & 2 ? WS_BORDER : 0) | (i & 1 ? UDS_HORZ : 0);
        buddy("50");
        ctl = make(1, st, 5, 5, 40, 30);
        S(UDM_SETRANGE, 0, MAKELPARAM(100, 0));
        P1("turned %x", st);
        size_of(ctl);
        SetWindowLongA(ctl, GWL_STYLE, (LONG)(st ^ UDS_HORZ));
        S(UDM_SETBUDDY, 0, 0);
        size_of(ctl);
        MoveWindow(ctl, 5, 5, 40, 30, FALSE);
        for (int k = 0; k < 4; k++) {
            S(UDM_SETPOS, 0, 50);
            S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(k & 1 ? 30 : 6, k & 2 ? 24 : 5));
            S(WM_LBUTTONUP, 0, MAKELPARAM(k & 1 ? 30 : 6, k & 2 ? 24 : 5));
            P1(" %d", S(UDM_GETPOS32, 0, 0));
        }
        S(UDM_SETBUDDY, bud, 0);
        size_of(ctl);
        end_rec();
        end();
    }
}

/* what the borders of the two do to the sizes */
static void borders(void)
{
    static const struct { DWORD style, ex; } b[] = {
        { 0, 0 }, { WS_BORDER, 0 }, { 0, WS_EX_CLIENTEDGE }, { WS_BORDER, WS_EX_CLIENTEDGE }, { 0, WS_EX_STATICEDGE }, { WS_DLGFRAME, 0 }, { WS_THICKFRAME, 0 },
        { 0, WS_EX_DLGMODALFRAME }, { WS_BORDER, WS_EX_STATICEDGE },
    };
    for (int of = 0; of < 2; of++)
        for (int i = 0; i < 9; i++)
            for (int k = 0; k < 4; k++) {
                DWORD st = WS_CHILD | WS_VISIBLE, side = (k & 1 ? UDS_ALIGNLEFT : UDS_ALIGNRIGHT) | (k & 2 ? UDS_HORZ : 0);
                bud = CreateWindowExA(of ? WS_EX_CLIENTEDGE : b[i].ex, "SmallEdit", "", st | (of ? WS_BORDER : b[i].style), 60, 20, 90, 24, par, (HMENU)78, GetModuleHandleA(NULL), NULL);
                ctl = CreateWindowExA(of ? b[i].ex : 0, "SmallUpDown", "", st | side | (of ? b[i].style : 0), 5, 5, 20, 30, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
                P4("%s borders %d, %x:", (int)(of ? "its" : "buddy's"), i, side, 0);
                size_of(ctl);
                P2(" style %x %x", GetWindowLongA(ctl, GWL_STYLE), GetWindowLongA(ctl, GWL_EXSTYLE));
                S(UDM_SETBUDDY, bud, 0);
                put(" beside");
                size_of(ctl);
                size_of(bud);
                P2(" style %x %x", GetWindowLongA(ctl, GWL_STYLE), GetWindowLongA(ctl, GWL_EXSTYLE));
                S(UDM_SETBUDDY, 0, 0);
                put(" alone");
                size_of(ctl);
                end_rec();
                end();
            }
}

/* ---------------------------------------------------------------- trackbar */

static void thumb(void)
{
    RECT r;
    P1(" length %d ", S(TBM_GETTHUMBLENGTH, 0, 0));
    S(TBM_GETTHUMBRECT, 0, &r);
    P2("%d high %d", r.right - r.left, r.bottom - r.top);
}
static void track(void)
{
    static const DWORD st[] = {
        0, TBS_FIXEDLENGTH, TBS_FIXEDLENGTH | TBS_ENABLESELRANGE | TBS_AUTOTICKS | TBS_TOOLTIPS, TBS_ENABLESELRANGE, TBS_VERT, TBS_VERT | TBS_FIXEDLENGTH, TBS_BOTH,
        TBS_NOTICKS, TBS_NOTHUMB, TBS_TOP | TBS_AUTOTICKS, TBS_BOTH | TBS_NOTICKS | TBS_FIXEDLENGTH,
    };
    for (int i = 0; i < 11; i++) {
        P1("style %x", st[i]);
        end_rec();
        T("made", ctl = make(2, st[i], 10, 10, 120, 50));
        T("drawn", UpdateWindow(ctl));
        T("thumb", thumb());
        SAY("length 15", TBM_SETTHUMBLENGTH, 15, 0);
        T("thumb", thumb());
        T("drawn", UpdateWindow(ctl));
        SAY("length 30", TBM_SETTHUMBLENGTH, 30, 0);
        T("thumb", thumb());
        T("drawn", UpdateWindow(ctl));
        SAY("length 0", TBM_SETTHUMBLENGTH, 0, 0);
        T("thumb", thumb());
        T("drawn", UpdateWindow(ctl));
        SAY("size message", WM_SIZE, 0, 0);
        T("drawn", UpdateWindow(ctl));
        T("thumb", thumb());
        for (int h = 6; h < 80; h += 13) {
            P1("size 90 by %d: ", h);
            MoveWindow(ctl, 10, 10, st[i] & TBS_VERT ? h : 90, st[i] & TBS_VERT ? 90 : h, TRUE);
            thumb();
            end_rec();
        }
        T("moved", MoveWindow(ctl, 12, 10, 90, 40, TRUE));
        T("larger", MoveWindow(ctl, 12, 10, 100, 60, TRUE));
        T("drawn", UpdateWindow(ctl));
        for (int now = 0; now < 2; now++) {
            put(now ? "at once" : "later");
            end_rec();
            SAY("position", TBM_SETPOS, now, 20 + now);
            SAY("the same", TBM_SETPOS, now, 20 + now);
            SAY("past the end", TBM_SETPOS, now, 200);
            SAY("range", TBM_SETRANGE, now, MAKELPARAM(0, 40 + now));
            SAY("least", TBM_SETRANGEMIN, now, 5 + now);
            SAY("most", TBM_SETRANGEMAX, now, 50 + now);
            SAY("selection", TBM_SETSEL, now, MAKELPARAM(10, 20));
            SAY("start", TBM_SETSELSTART, now, 12);
            SAY("end", TBM_SETSELEND, now, 18);
            SAY("no selection", TBM_CLEARSEL, now, 0);
            SAY("ticks away", TBM_CLEARTICS, now, 0);
            T("drawn", UpdateWindow(ctl));
        }
        SAY("tick", TBM_SETTIC, 0, 9);
        SAY("tick steps", TBM_SETTICFREQ, 3, 0);
        SAY("ticks", TBM_GETNUMTICS, 0, 0);
        SAY("page", TBM_SETPAGESIZE, 0, 7);
        SAY("line", TBM_SETLINESIZE, 0, 2);
        SAY("colour", WM_SYSCOLORCHANGE, 0, 0);
        T("drawn", UpdateWindow(ctl));
        T("focus", SetFocus(ctl));
        T("drawn", UpdateWindow(ctl));
        SAY("right", WM_KEYDOWN, VK_RIGHT, 1);
        T("drawn", UpdateWindow(ctl));
        SAY("right up", WM_KEYUP, VK_RIGHT, 0xC0000001);
        T("off", EnableWindow(ctl, FALSE));
        T("drawn", UpdateWindow(ctl));
        T("on", EnableWindow(ctl, TRUE));
        T("focus away", SetFocus(par));
        T("drawn", UpdateWindow(ctl));
        T("destroyed", DestroyWindow(ctl));
        ctl = NULL;
        end();
    }
}

static void geometry(void)
{
    static const DWORD st[] = {
        0, TBS_ENABLESELRANGE, TBS_FIXEDLENGTH, TBS_FIXEDLENGTH | TBS_ENABLESELRANGE, TBS_VERT, TBS_VERT | TBS_FIXEDLENGTH | TBS_LEFT, TBS_TOP, TBS_BOTH,
        TBS_NOTICKS, TBS_BOTH | TBS_NOTICKS, TBS_VERT | TBS_BOTH, TBS_VERT | TBS_LEFT, TBS_FIXEDLENGTH | TBS_TOP, TBS_FIXEDLENGTH | TBS_BOTH,
        TBS_TOP | TBS_NOTICKS, TBS_BOTH | TBS_TOP, TBS_BOTH | TBS_ENABLESELRANGE,
    };
    for (int i = 0; i < 17; i++) {
        int v = (st[i] & TBS_VERT) != 0;
        for (int k = 0; k < (st[i] & TBS_FIXEDLENGTH ? 44 : 50); k++) {
            ctl = make(2, st[i], 10, 10, v ? 60 : 120, v ? 120 : 60);
            if (st[i] & TBS_FIXEDLENGTH)
                S(TBM_SETTHUMBLENGTH, k, 0);
            else
                MoveWindow(ctl, 10, 10, v ? k : 120, v ? 120 : k, FALSE);
            UpdateWindow(ctl);
            P2("style %x, %d:", st[i], k);
            P1(" length %d", S(TBM_GETTHUMBLENGTH, 0, 0));
            RECT r;
            S(TBM_GETTHUMBRECT, 0, &r);
            put(" thumb ");
            put_rect(&r);
            S(TBM_GETCHANNELRECT, 0, &r);
            put(" channel ");
            put_rect(&r);
            S(TBM_SETTIC, 0, 1);
            S(TBM_SETTIC, 0, 50);
            S(TBM_SETTIC, 0, 99);
            P2(" ticks %d %d", S(TBM_GETTICPOS, 0, 0), S(TBM_GETTICPOS, 1, 0));
            P1(" %d", S(TBM_GETTICPOS, 2, 0));
            S(TBM_SETPOS, 1, 37);
            S(TBM_GETTHUMBRECT, 0, &r);
            put(" at 37 ");
            put_rect(&r);
            S(TBM_SETPOS, 1, 100);
            S(TBM_GETTHUMBRECT, 0, &r);
            put(" end ");
            put_rect(&r);
            end_rec();
            end();
        }
    }
}
static void track_looks(void)
{
    static const DWORD st[] = {
        0, TBS_TOP, TBS_BOTH, TBS_NOTICKS, TBS_VERT, TBS_VERT | TBS_LEFT, TBS_VERT | TBS_BOTH, TBS_ENABLESELRANGE, TBS_VERT | TBS_ENABLESELRANGE,
        TBS_ENABLESELRANGE | TBS_TOP, TBS_FIXEDLENGTH, TBS_FIXEDLENGTH | TBS_TOP, TBS_NOTHUMB, TBS_FIXEDLENGTH | TBS_BOTH | TBS_ENABLESELRANGE,
        TBS_FIXEDLENGTH | TBS_VERT, TBS_FIXEDLENGTH | TBS_VERT | TBS_LEFT,
    };
    int index[PAINTS];
    COLORREF was[PAINTS];
    for (int i = 0; i < PAINTS; i++)
        was[i] = GetSysColor(index[i] = paints[i].index);
    set_paints(RGB(255, 255, 255), RGB(128, 128, 0));
    for (int i = 0; i < 16; i++)
        for (int how = 0; how < (st[i] & TBS_FIXEDLENGTH ? 9 : 4); how++) {
            if (how == 4 && (st[i] & TBS_ENABLESELRANGE))
                continue;           /* a thumb one pixel wide */
            int v = (st[i] & TBS_VERT) != 0;
            ctl = make(2, st[i], 10, 10, v ? 46 : 80, v ? 80 : 46);
            if (st[i] & TBS_FIXEDLENGTH)
                S(TBM_SETTHUMBLENGTH, how < 4 ? 10 + 3 * how : how, 0);
            S(TBM_SETRANGE, 0, MAKELPARAM(0, 10));
            S(TBM_SETTIC, 0, 3);
            S(TBM_SETTIC, 0, 7);
            S(TBM_SETPOS, 0, how == 2 ? 10 : 4 + how);
            S(TBM_SETSEL, 0, MAKELPARAM(2 + how, 6 + how));
            if (how == 1)
                EnableWindow(ctl, FALSE);
            if (how == 2)
                SetFocus(ctl);
            if (how == 3) {
                UpdateWindow(ctl);
                RECT t;
                S(TBM_GETTHUMBRECT, 0, &t);
                S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((t.left + t.right) / 2, (t.top + t.bottom) / 2));
            }
            InvalidateRect(ctl, NULL, TRUE);
            UpdateWindow(ctl);
            RECT r;
            GetWindowRect(ctl, &r);
            P2("style %x, %d: ", st[i], how);
            picture(ctl, &r);
            end_rec();
            SetFocus(par);
            if (how == 3)
                S(WM_LBUTTONUP, 0, 0);
            end();
        }
    /* selections of no length, or none */
    for (int i = 0; i < 6; i++) {
        static const int sel[][2] = { { 0, 0 }, { 5, 5 }, { 8, 3 }, { 0, 0 }, { 0, 10 }, { 0, 0 } };
        ctl = make(2, TBS_ENABLESELRANGE, 10, 10, 80, 46);
        S(TBM_SETRANGE, 1, MAKELPARAM(i == 3 ? 5 : 0, 10));
        if (i)
            S(TBM_SETSEL, 1, MAKELPARAM(sel[i][0], sel[i][1]));
        if (i == 3)
            S(TBM_CLEARSEL, 1, 0);
        P1("selection %d: ", i);
        RECT r;
        GetWindowRect(ctl, &r);
        picture(ctl, &r);
        end_rec();
        end();
    }
    /* progress bars and up-down controls */
    static const struct { DWORD style, ex; } b[] = { { 0, 0 }, { WS_BORDER, 0 }, { 0, WS_EX_CLIENTEDGE }, { PBS_SMOOTH, 0 }, { PBS_VERTICAL, 0 } };
    for (int i = 0; i < 5; i++)
        for (int at = 0; at <= 100; at += at == 90 ? 1 : 9) {
            int v = i == 4;
            ctl = CreateWindowExA(b[i].ex, "SmallProgress", "", WS_CHILD | WS_VISIBLE | b[i].style, 10, 10, v ? 17 : 80, v ? 80 : 17, par, NULL, GetModuleHandleA(NULL), NULL);
            S(PBM_SETPOS, at, 0);
            UpdateWindow(ctl);
            P4("progress %d, %d: style %x %x ", i, at, GetWindowLongA(ctl, GWL_STYLE), GetWindowLongA(ctl, GWL_EXSTYLE));
            RECT r;
            GetWindowRect(ctl, &r);
            picture(ctl, &r);
            end_rec();
            end();
        }
    for (int i = 0; i < 6; i++) {
        ctl = make(1, WS_VISIBLE | (i & 1 ? UDS_HORZ : 0), 10, 10, i & 1 ? 24 : 16, i & 1 ? 16 : 24);
        S(UDM_SETRANGE, 0, MAKELPARAM(100, 0));
        if (i > 3)
            EnableWindow(ctl, FALSE);
        else if (i > 1)
            S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 4));
        UpdateWindow(ctl);
        P1("up-down %d: ", i);
        RECT r;
        GetWindowRect(ctl, &r);
        picture(ctl, &r);
        end_rec();
        S(WM_LBUTTONUP, 0, 0);
        end();
    }
    SetSysColors(PAINTS, index, was);
    pump();
}
static void selections(const char *when)
{
    T(when, P2(" selected %d %d", S(TBM_GETSELSTART, 0, 0), S(TBM_GETSELEND, 0, 0)));
}
static void each_then_drawn(void)
{
    ctl = make(2, TBS_ENABLESELRANGE, 10, 10, 120, 50);
    selections("made");
    S(TBM_SETSEL, 0, MAKELPARAM(8, 3));
    selections("8 to 3");
    S(TBM_SETSEL, 0, MAKELPARAM(20, 40));
    S(TBM_SETSELSTART, 0, 50);
    selections("start 50");
    S(TBM_SETSELEND, 0, 30);
    selections("end 30");
    S(TBM_SETSEL, 0, MAKELPARAM(20, 40));
    S(TBM_SETSELEND, 0, 10);
    selections("end 10");
    S(TBM_SETSEL, 0, MAKELPARAM(-5, 200));
    selections("-5 to 200");
    S(TBM_SETSELSTART, 0, 150);
    selections("start 150");
    S(TBM_SETSELEND, 0, -20);
    selections("end -20");
    S(TBM_SETSEL, 0, MAKELPARAM(20, 40));
    S(TBM_SETRANGE, 0, MAKELPARAM(30, 35));
    selections("range 30 to 35");
    S(TBM_SETRANGE, 0, MAKELPARAM(50, 60));
    selections("range 50 to 60");
    S(TBM_CLEARSEL, 0, 0);
    selections("cleared");
    end();
    ctl = make(2, TBS_ENABLESELRANGE, 10, 10, 120, 50);
    UpdateWindow(ctl);
#define D(name, m, w, l) do { SAY(name, m, w, l); T("then", UpdateWindow(ctl)); } while (0)
    for (int now = 0; now < 2; now++) {
        D("position", TBM_SETPOS, now, 20 + now);
        D("the same", TBM_SETPOS, now, 20 + now);
        D("range", TBM_SETRANGE, now, MAKELPARAM(0, 40 + now));
        D("least", TBM_SETRANGEMIN, now, 5 + now);
        D("most", TBM_SETRANGEMAX, now, 50 + now);
        D("selection", TBM_SETSEL, now, MAKELPARAM(10, 20));
        D("start", TBM_SETSELSTART, now, 12);
        D("end", TBM_SETSELEND, now, 18);
        D("no selection", TBM_CLEARSEL, now, 0);
        D("ticks away", TBM_CLEARTICS, now, 0);
        D("tick", TBM_SETTIC, now, 9);
        D("tick steps", TBM_SETTICFREQ, 3, now);
        D("tool tips", TBM_SETTIPSIDE, now, 0);
        D("buddy", TBM_SETBUDDY, now, 0);
        D("size", WM_SIZE, 0, 0);
    }
    end();
}

/* ---------------------------------------------------------------- header */

static void lay_out(const char *what)
{
    RECT r = { 3, 4, 203, 104 };
    WINDOWPOS w;
    HDLAYOUT l = { &r, &w };
    zero(&w, sizeof w);
    w.hwnd = (HWND)0x1234;
    w.hwndInsertAfter = (HWND)0x4321;
    w.flags = 0x7777;
    put(what);
    P1(" =%d", S(HDM_LAYOUT, 0, &l));
    P4(" %d %d %d %d", w.x, w.y, w.cx, w.cy);
    P2(" after %x flags %x rest ", w.hwndInsertAfter, w.flags);
    put_rect(&r);
    end_rec();
}
static void items(int n)
{
    static char *const names[] = { "Name", "Size", "Third" };
    for (int i = 0; i < n; i++) {
        HDITEMA it;
        zero(&it, sizeof it);
        it.mask = HDI_TEXT | HDI_WIDTH | HDI_FORMAT;
        it.cxy = 40 + 10 * i;
        it.pszText = names[i];
        it.fmt = HDF_STRING;
        S(HDM_INSERTITEMA, i, &it);
    }
}
static void header(void)
{
    static const DWORD st[] = { 0, WS_BORDER, HDS_BUTTONS, WS_BORDER | HDS_BUTTONS, HDS_HIDDEN, HDS_HIDDEN | WS_BORDER, HDS_DRAGDROP | HDS_FULLDRAG, CCS_NODIVIDER, WS_DLGFRAME, WS_THICKFRAME };
    static const int tall[] = { -8, -11, -12, -13, -16, -20, -24, -32, 10, 13, 15, 16, 20, 40 };
    for (int i = 0; i < 10; i++) {
        P1("style %x", st[i]);
        end_rec();
        ctl = make(3, st[i], 0, 0, 0, 0);
        lay_out("no items");
        items(3);
        lay_out("items");
        for (int k = 0; k < 14; k++) {
            HFONT f = CreateFontA(tall[k], 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, FIXED_PITCH | FF_MODERN, "Courier New");
            TEXTMETRICA tm;
            HDC dc = GetDC(NULL);
            HGDIOBJ o = SelectObject(dc, f);
            GetTextMetricsA(dc, &tm);
            SelectObject(dc, o);
            ReleaseDC(NULL, dc);
            S(WM_SETFONT, f, 0);
            RECT r = { 0, 0, 200, 200 };
            WINDOWPOS w;
            HDLAYOUT l = { &r, &w };
            S(HDM_LAYOUT, 0, &l);
            P1("font %d: ", tall[k]);
            P1("%d more than the font", st[i] & HDS_HIDDEN ? w.cy : w.cy - tm.tmHeight);
            end_rec();
            S(WM_SETFONT, 0, 0);
            DeleteObject(f);
        }
        end();
    }
    for (int i = 0; i < 4; i++) {
        P1("style %x, where", st[i]);
        end_rec();
        ctl = make(3, st[i], 10, 10, 200, 20);
        items(3);
        if (i == 2)
            S(HDM_DELETEITEM, 1, 0);
        for (int y = -30; y <= 45; y += 15)
            for (int x = -20; x < 230; x += x < 30 || x > 170 ? 9 : 4) {
                HDHITTESTINFO h = { { x, y }, 0x5555, 77 };
                P2("%d,%d", x, y);
                P1(" =%d", S(HDM_HITTEST, 0, &h));
                P2(" %x %d", h.flags, h.iItem);
                end_rec();
            }
        end();
    }
    /* every point across items of many widths */
    for (int i = 0; i < 2; i++) {
        static const int wide[] = { 40, 10, 0, 3, 20, 17, 0, 0, 33, 16, 15, 1 };
        ctl = make(3, i ? HDS_BUTTONS : 0, 10, 10, 200, 20);
        items(1);
        for (int k = 0; k < 12; k++) {
            HDITEMA it;
            zero(&it, sizeof it);
            it.mask = HDI_WIDTH;
            it.cxy = wide[k];
            if (k)
                S(HDM_INSERTITEMA, k, &it);
        }
        for (int x = 0; x < 200; x++) {
            HDHITTESTINFO h = { { x, 5 }, 0, 0 };
            S(HDM_HITTEST, 0, &h);
            P1("at %d:", x);
            P2(" %x %d", h.flags, h.iItem);
            end_rec();
        }
        end();
    }
    for (int y = -2; y < 24; y++) {
        ctl = make(3, 0, 10, 10, 200, 20);
        HDHITTESTINFO h = { { 5, y }, 0, 0 };
        S(HDM_HITTEST, 0, &h);
        P2("nothing in it, y %d: %x", y, h.flags);
        P1(" %d", h.iItem);
        end_rec();
        end();
    }
}
static void header_messages(void)
{
    static const DWORD st[] = { 0, WS_BORDER | HDS_BUTTONS, HDS_DRAGDROP };
    for (int i = 0; i < 3; i++) {
        P1("style %x", st[i]);
        end_rec();
        T("made", ctl = make(3, st[i], 0, 0, 200, 20));
        T("item", items(1));
        T("drawn", UpdateWindow(ctl));
        SAY("font", WM_SETFONT, GetStockObject(ANSI_FIXED_FONT), 0);
        T("drawn", UpdateWindow(ctl));
        SAY("font, at once", WM_SETFONT, GetStockObject(ANSI_FIXED_FONT), 1);
        T("drawn", UpdateWindow(ctl));
        T("size", MoveWindow(ctl, 0, 0, 180, 18, TRUE));
        HDITEMA it;
        zero(&it, sizeof it);
        it.mask = HDI_WIDTH;
        it.cxy = 70;
        SAY("width", HDM_SETITEMA, 0, &it);
        T("drawn", UpdateWindow(ctl));
        for (UINT mask = HDI_HEIGHT; mask <= HDI_ORDER; mask <<= 1)
            if (mask != HDI_BITMAP) {
                it.mask = mask;
                it.cxy = 60 + (int)mask;
                it.pszText = "other";
                it.fmt = HDF_RIGHT | HDF_STRING;
                it.iOrder = 0;
                P1("mask %x ", mask);
                SAY("set", HDM_SETITEMA, 0, &it);
                T("drawn", UpdateWindow(ctl));
            }
        T("off", EnableWindow(ctl, FALSE));
        T("on", EnableWindow(ctl, TRUE));
        T("focus", SetFocus(ctl); P1(" has it %d", GetFocus() == ctl));
        SAY("pictures", HDM_SETIMAGELIST, 0, 0);
        T("drawn", UpdateWindow(ctl));
        SAY("delete", HDM_DELETEITEM, 0, 0);
        T("drawn", UpdateWindow(ctl));
        SetFocus(par);
        T("destroyed", DestroyWindow(ctl));
        ctl = NULL;
        end();
    }
}

void test_smallctl(void)
{
    static const WNDPROC procs[NAROUND] = { p0, p1, p2, p3, p4 };
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { .lpfnWndProc = par_proc, .hInstance = inst, .lpszClassName = "SMALLCTL", .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1) };
    RegisterClassA(&wc);
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *) = (void *)GetProcAddress(cc, "InitCommonControlsEx");
    INITCOMMONCONTROLSEX ic = { sizeof ic, 0xFF };
    make_updown = (void *)GetProcAddress(cc, "CreateUpDownControl");
    if (!init || !init(&ic) || !make_updown)
        fail(RECORDS_CHECK, "COMCTL32");
    for (int i = 0; i < NAROUND; i++) {
        WNDCLASSA c;
        zero(&c, sizeof c);
        if (!GetClassInfoA(NULL, around[i].of, &c))
            fail(RECORDS_CHECK, around[i].of);
        around[i].old = c.lpfnWndProc;
        c.lpfnWndProc = procs[i];
        c.lpszClassName = around[i].name;
        c.hInstance = inst;
        c.style &= ~(UINT)CS_GLOBALCLASS;
        RegisterClassA(&c);
    }
    SetCursorPos(600, 440);
    par = CreateWindowExA(WS_EX_TOPMOST, "SMALLCTL", "", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 440, 200, NULL, NULL, inst, NULL);
    SetForegroundWindow(par);
    SetFocus(par);
    pump();
    HWINEVENTHOOK k = SetWinEventHook(EVENT_MIN, EVENT_MAX, inst, on_event, GetCurrentProcessId(), 0, WINEVENT_INCONTEXT);
    rects();
    group("rectangles", 0xBA1020E9);
    progress();
    group("progress bar", 0x27E9A083);
    numbers();
    group("numbers of a buddy", 0x17247FDE);
    buddies();
    group("up-down control and buddy", 0x80FB6184);
    borders();
    group("borders", 0x494806C2);
    turned();
    group("an up-down control turned", 0xBCFED2A8);
    track();
    group("trackbar", 0xF45AA70C);
    geometry();
    group("parts of a trackbar", 0x69D886F9);
    each_then_drawn();
    group("what a trackbar draws later", 0xB2E40C8D);
    track_looks();
    group("how they look", 0x0B2F66BD);
    header();
    group("header", 0x005A77F5);
    header_messages();
    group("messages of a header", 0xC662AD9E);
    UnhookWinEvent(k);
    DestroyWindow(par);
    for (int i = 0; i < NAROUND; i++)
        UnregisterClassA(around[i].name, inst);
    UnregisterClassA("SMALLCTL", inst);
}

#ifdef ALONE
RECORDS_MAIN("SMALLCTL", test_smallctl)
#endif
