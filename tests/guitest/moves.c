/* SPDX-License-Identifier: GPL-2.0-or-later
 * Which pixels of a window go along when it moves, on its own and in a
 * batch (DeferWindowPos), and what is painted: the messages, the update
 * regions after the call and the pixels, some of them old ones, before and
 * after the painting. Every case makes a record. GUITEST compares a
 * checksum of the records of a group with the one of Windows 98 SE.
 * MOVETEST.EXE (ALONE) is only this, for Windows 98 too, where GUITEST
 * does not load, and prints the records. */
#include "guitest.h"
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 220
#include "records.h"

enum { P, A, B, C, D, E, WINDOWS };      /* E is a child of A */
#define KIDS 4
static HWND win[WINDOWS], pop[3], lid;
static int listening, painted;          /* painted: with the colours of a repaint */

static const char *name_of(HWND h)
{
    static const char names[WINDOWS][2] = { "P", "A", "B", "C", "D", "E" };
    for (int i = 0; i < WINDOWS; i++)
        if (h && win[i] == h)
            return names[i];
    for (int i = 0; i < 3; i++)
        if (h && pop[i] == h)
            return i == 0 ? "X" : i == 1 ? "Y" : "Z";
    return "?";
}

/* The 20 colours that every depth has. A window has two for what it drew
 * first, its left and its right half, and one for what it paints again. */
static const struct { COLORREF c; char is; } inks[] = {
    { RGB(255, 255, 255), '.' },        /* P's background */
    { RGB(0, 0, 0), '#' },              /* the frames */
    { RGB(128, 0, 0), 'a' }, { RGB(255, 0, 0), 'A' }, { RGB(0, 128, 0), 'b' }, { RGB(0, 255, 0), 'B' },
    { RGB(0, 0, 128), 'c' }, { RGB(0, 0, 255), 'C' }, { RGB(128, 128, 0), 'd' }, { RGB(255, 255, 0), 'D' },
    { RGB(128, 0, 128), 'e' }, { RGB(255, 0, 255), 'E' }, { RGB(0, 255, 255), '+' }, { RGB(128, 128, 128), '%' },
};

static void colour(HDC dc, int x, int y, int cx, int cy, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    RECT r = { x, y, x + cx, y + cy };
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static LRESULT CALLBACK move_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (listening) {
        const char *what = m == WM_PAINT ? ".paint" : m == WM_NCPAINT ? ".frame" : m == WM_ERASEBKGND ? ".erase" :
                           m == WM_WINDOWPOSCHANGED ? ".placed" : NULL;
        if (what) {
            put(" ");
            put(name_of(h));
            put(what);
        }
        if (m == WM_NCPAINT && w > 1) {
            HRGN g = CreateRectRgn(0, 0, 0, 0);
            CombineRgn(g, (HRGN)w, NULL, RGN_COPY);
            put_region(g);
            DeleteObject(g);
        }
        if (m == WM_ERASEBKGND) {
            RECT r = { 9, 9, 9, 9 };
            P1("%d", GetClipBox((HDC)w, &r));
            put_rect(&r);
        }
    }
    if (m == WM_PAINT) {
        PAINTSTRUCT p;
        RECT r;
        HDC dc = BeginPaint(h, &p);
        if (listening) {
            put("[");
            put_rect(&p.rcPaint);
            put("]");
        }
        GetClientRect(h, &r);
        int id = GetWindowLongA(h, GWL_STYLE) & WS_CHILD ? GetDlgCtrlID(h) : 0;
        if (id) {                       /* one of the hundred */
            colour(dc, 0, 0, r.right / 2, r.bottom, inks[2 + id % 10].c);
            colour(dc, r.right / 2, 0, r.right, r.bottom, inks[2 + id / 10 % 10].c);
        }
        for (int i = A; i < WINDOWS; i++)
            if (h == win[i] || (i >= B && i <= D && h == pop[i - B])) {
                int half = r.right / 2;
                if (painted)
                    colour(dc, 0, 0, r.right, r.bottom, RGB(0, 255, 255));
                else {
                    colour(dc, 0, 0, half, r.bottom, inks[2 * i].c);
                    colour(dc, half, 0, r.right - half, r.bottom, inks[2 * i + 1].c);
                }
            }
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static void unmake(void)
{
    listening = painted = 0;
    if (lid)
        DestroyWindow(lid);
    if (win[P])
        DestroyWindow(win[P]);
    lid = NULL;
    for (int i = 0; i < 3; i++) {
        if (pop[i])
            DestroyWindow(pop[i]);
        pop[i] = NULL;
    }
    for (int i = 0; i < WINDOWS; i++)
        win[i] = NULL;
    pump();
}

static const char *cls;
static DWORD parent_style, child_style;

/* four children of 40 x 24 in a row, on a parent of 240 x 90 */
static void make(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    unmake();
    win[P] = CreateWindowExA(0, "MOVETEST", "", WS_POPUP | WS_VISIBLE | parent_style, 100, 100, 240, 90, NULL, NULL, inst, NULL);
    for (int i = 0; i < KIDS; i++)
        win[A + i] = CreateWindowExA(0, cls, "", WS_CHILD | WS_VISIBLE | WS_BORDER | child_style, 10 + i * 56, 20, 40, 24, win[P], NULL, inst, NULL);
    win[E] = CreateWindowExA(0, cls, "", WS_CHILD | WS_VISIBLE, 4, 6, 16, 8, win[A], NULL, inst, NULL);
    pump();
    UpdateWindow(win[P]);
    pump();
}

/* what every fourth pixel is, a row of 60 for every sixth line */
static void look(void)
{
    HDC dc = GetDC(NULL);
    char row[64];
    for (int y = 1; y < 90; y += 6) {
        int n = 0;
        for (int x = 1; x < 240; x += 4) {
            COLORREF c = GetPixel(dc, 100 + x, 100 + y);
            char is = '?';
            for (unsigned i = 0; i < sizeof inks / sizeof *inks; i++)
                if (inks[i].c == c)
                    is = inks[i].is;
            row[n++] = is;
        }
        while (n && row[n - 1] == '.')
            n--;
        row[n] = 0;
        put("/");
        put(row);
    }
    ReleaseDC(NULL, dc);
}

static void begin(const char *what)
{
    make();
    put(what);
    put(":");
    painted = 1;
}
static void end(void)
{
    HRGN g = CreateRectRgn(0, 0, 0, 0);
    listening = 0;
    put(" |");
    for (int i = 0; i < WINDOWS; i++)
        if (win[i] && GetUpdateRgn(win[i], g, FALSE) != NULLREGION) {
            put(" ");
            put(name_of(win[i]));
            put_region(g);
        }
    for (int i = 0; i < 3; i++)
        if (pop[i] && GetUpdateRgn(pop[i], g, FALSE) != NULLREGION) {
            put(" ");
            put(name_of(pop[i]));
            put_region(g);
        }
    DeleteObject(g);
    put(" | ");
    look();
    put(" |");
    listening = 1;
    UpdateWindow(win[P]);
    pump();
    listening = 0;
    put(" | ");
    look();
    end_rec();
}

struct to { int i, x, y, cx, cy; UINT f; HWND after; };
#define KEEP (SWP_NOZORDER | SWP_NOACTIVATE)
#define MOVE (KEEP | SWP_NOSIZE)

/* how: 0 a batch, 1 SetWindowPos, 2 MoveWindow */
static void go(int how, const struct to *t, int n)
{
    listening = 1;
    HDWP d = how ? NULL : BeginDeferWindowPos(n);
    for (int k = 0; k < n; k++) {
        HWND h = win[t[k].i];
        if (how == 0)
            d = DeferWindowPos(d, h, t[k].after, t[k].x, t[k].y, t[k].cx, t[k].cy, t[k].f);
        else if (how == 1)
            SetWindowPos(h, t[k].after, t[k].x, t[k].y, t[k].cx, t[k].cy, t[k].f);
        else
            MoveWindow(h, t[k].x, t[k].y, t[k].cx ? t[k].cx : 40, t[k].cy ? t[k].cy : 24, !(t[k].f & SWP_NOREDRAW));
    }
    if (d)
        EndDeferWindowPos(d);
}

#define CASE(name, ...) do { \
    static const struct to t[] = { __VA_ARGS__ }; \
    for (int how = 0; how < 3; how++) { \
        begin(name); \
        P1(" %d", how); \
        go(how, t, (int)(sizeof t / sizeof *t)); \
        end(); \
    } } while (0)

static void cases(void)
{
    CASE("a little", { A, 14, 24, 0, 0, MOVE }, { B, 70, 24, 0, 0, MOVE }, { C, 126, 24, 0, 0, MOVE }, { D, 182, 24, 0, 0, MOVE });
    CASE("down", { A, 10, 60, 0, 0, MOVE }, { B, 66, 60, 0, 0, MOVE });
    CASE("to the next place", { A, 66, 20, 0, 0, MOVE }, { B, 122, 20, 0, 0, MOVE }, { C, 178, 20, 0, 0, MOVE }, { D, 10, 20, 0, 0, MOVE });
    CASE("to the one before", { B, 10, 20, 0, 0, MOVE }, { C, 66, 20, 0, 0, MOVE }, { D, 122, 20, 0, 0, MOVE }, { A, 178, 20, 0, 0, MOVE });
    CASE("two change places", { A, 66, 20, 0, 0, MOVE }, { B, 10, 20, 0, 0, MOVE });
    CASE("half onto the next, which moves half", { A, 34, 20, 0, 0, MOVE }, { B, 90, 20, 0, 0, MOVE }, { C, 146, 20, 0, 0, MOVE });
    CASE("the same, last first", { C, 146, 20, 0, 0, MOVE }, { B, 90, 20, 0, 0, MOVE }, { A, 34, 20, 0, 0, MOVE });
    CASE("onto one that stays", { A, 54, 30, 0, 0, MOVE });
    CASE("under one that stays", { C, 76, 30, 0, 0, MOVE });
    CASE("off one that stays", { B, 30, 30, 0, 0, MOVE }, { B, 66, 20, 0, 0, MOVE });
    CASE("over the edge", { A, -20, 20, 0, 0, MOVE }, { B, 66, 78, 0, 0, MOVE }, { D, 220, 20, 0, 0, MOVE });
    /* not A: Windows 98 SE leaves the old pixels of a child in one that is moved without its own */
    CASE("without the pixels", { B, 70, 24, 0, 0, MOVE | SWP_NOCOPYBITS }, { C, 126, 24, 0, 0, MOVE });
    CASE("not drawn", { A, 14, 24, 0, 0, MOVE | SWP_NOREDRAW }, { B, 70, 24, 0, 0, MOVE });
    CASE("larger", { A, 14, 24, 48, 28, KEEP }, { B, 70, 24, 48, 28, KEEP }, { C, 126, 24, 48, 24, KEEP }, { D, 182, 24, 40, 28, KEEP });
    CASE("smaller", { A, 14, 24, 30, 20, KEEP }, { B, 70, 24, 30, 20, KEEP }, { C, 126, 24, 30, 24, KEEP }, { D, 182, 24, 40, 20, KEEP });
    CASE("one of each", { A, 14, 24, 48, 28, KEEP }, { B, 70, 24, 0, 0, MOVE }, { C, 0, 0, 0, 0, MOVE | SWP_NOMOVE | SWP_HIDEWINDOW },
         { D, 182, 24, 0, 0, MOVE | SWP_FRAMECHANGED });
    CASE("the inner one", { E, 14, 2, 0, 0, MOVE });
    CASE("the inner one after the outer", { A, 34, 20, 0, 0, MOVE }, { A, 10, 20, 0, 0, MOVE }, { E, 20, 8, 0, 0, MOVE });
    CASE("one twice", { B, 70, 30, 0, 0, MOVE }, { C, 126, 24, 0, 0, MOVE }, { B, 60, 60, 0, 0, MOVE });
    CASE("shown and hidden", { A, 14, 24, 0, 0, MOVE | SWP_HIDEWINDOW }, { B, 20, 20, 0, 0, MOVE }, { A, 70, 50, 0, 0, MOVE | SWP_SHOWWINDOW });

    for (int how = 0; how < 3; how++) { /* raised as they move */
        struct to t[] = { { C, 40, 20, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE, HWND_TOP }, { A, 60, 28, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE, HWND_BOTTOM } };
        begin("raised and lowered");
        P1(" %d", how);
        go(how, t, 2);
        end();
    }
    static const struct to pops[] = { { 0, 130, 120, 0, 0, MOVE }, { 1, 160, 140, 0, 0, MOVE }, { 2, 280, 105, 0, 0, MOVE } };
    for (int how = 0; how < 2; how++) { /* top-level windows, the last one first on the screen */
        HDWP d = BeginDeferWindowPos(3);
        begin("top-level windows");
        P1(" %d", how);
        painted = 0;
        for (int i = 0; i < 3; i++) {
            pop[i] = CreateWindowExA(WS_EX_TOPMOST, cls, "", WS_POPUP | WS_VISIBLE | WS_BORDER, 110 + i * 50, 110, 40, 30, NULL, NULL,
                                     GetModuleHandleA(NULL), NULL);
            UpdateWindow(pop[i]);
            pump();
        }
        painted = listening = 1;
        for (int i = 0; i < 3; i++)
            if (how)
                SetWindowPos(pop[i], NULL, pops[i].x, pops[i].y, 0, 0, MOVE);
            else
                d = DeferWindowPos(d, pop[i], NULL, pops[i].x, pops[i].y, 0, 0, MOVE);
        EndDeferWindowPos(d);
        end();
    }
    static const struct to all[] = { { A, 14, 24, 0, 0, MOVE }, { B, 70, 24, 0, 0, MOVE }, { C, 126, 24, 0, 0, MOVE }, { D, 182, 24, 0, 0, MOVE } };
    static const RECT part = { 8, 6, 20, 14 };
    for (int how = 0; how < 3; how++) {
        begin("a part is invalid");
        P1(" %d", how);
        InvalidateRect(win[B], &part, TRUE);
        InvalidateRect(win[C], NULL, TRUE);
        go(how, all, KIDS);
        end();
        begin("the parent is invalid");
        P1(" %d", how);
        InvalidateRect(win[P], NULL, TRUE);
        go(how, all, KIDS);
        end();
        begin("under another window");
        P1(" %d", how);
        lid = CreateWindowExA(WS_EX_TOPMOST, "MOVETEST", "", WS_POPUP | WS_VISIBLE, 130, 90, 60, 45, NULL, NULL, GetModuleHandleA(NULL), NULL);
        UpdateWindow(lid);
        go(how, all, KIDS);
        end();
        begin("overlapping");
        P1(" %d", how);
        painted = 0;
        for (int i = 0; i < KIDS; i++)
            SetWindowPos(win[A + i], NULL, 10 + i * 30, 20 + i * 8, 0, 0, MOVE);
        UpdateWindow(win[P]);
        pump();
        painted = 1;
        static const struct to on[] = { { A, 16, 26, 0, 0, MOVE }, { B, 46, 34, 0, 0, MOVE }, { C, 76, 42, 0, 0, MOVE }, { D, 106, 50, 0, 0, MOVE } };
        go(how, on, KIDS);
        end();
    }
}

/* A hundred children: more rectangles than a region of ours holds. What is
 * painted again may differ then, the picture must not. One by one only the first
 * steps: Windows 98 SE itself leaves old pixels in children that lie on each
 * other on the way, and a coarser region paints over some of those. */
#define MANY 100
static void many(DWORD style)
{
    static HWND kid[MANY];
    static struct { BITMAPINFOHEADER h; } bi = { { sizeof(BITMAPINFOHEADER), 240, 90, 1, 24, BI_RGB, 0, 0, 0, 0, 0 } };
    static const struct { const char *name; int by, dx, dy; UINT f; } step[] = {
        { "a little", 0, 3, 2, 0 }, { "back", 0, 0, 0, 0 }, { "to the next place", 1, 0, 0, 0 }, { "down a row", 11, 2, 1, 0 },
        { "back over it", 0, 0, 0, 0 }, { "half over the next", 0, 12, 0, 0 }, { "without the pixels", 0, 1, 1, SWP_NOCOPYBITS },
    };
    HINSTANCE inst = GetModuleHandleA(NULL);
    BYTE *bits;
    unmake();
    win[P] = CreateWindowExA(0, "MOVETEST", "", WS_POPUP | WS_VISIBLE | style, 100, 100, 240, 90, NULL, NULL, inst, NULL);
    for (int i = 0; i < MANY; i++)
        kid[i] = CreateWindowExA(0, "MOVETEST", "", WS_CHILD | WS_VISIBLE | WS_BORDER, i % 10 * 24, i / 10 * 9, 20, 7, win[P], (HMENU)(UINT_PTR)(i + 1), inst, NULL);
    pump();
    HDC dc = GetDC(NULL), mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0), old = SelectObject(mem, bmp);
    for (int how = 0; how < 2; how++)
        for (unsigned k = 0; k < (how ? 3 : sizeof step / sizeof *step); k++) {
            HDWP d = how ? NULL : BeginDeferWindowPos(MANY);
            for (int i = 0; i < MANY; i++) {
                int at = (i + step[k].by) % MANY, x = at % 10 * 24 + step[k].dx, y = at / 10 * 9 + step[k].dy;
                if (how)
                    SetWindowPos(kid[i], NULL, x, y, 0, 0, MOVE | step[k].f);
                else
                    d = DeferWindowPos(d, kid[i], NULL, x, y, 0, 0, MOVE | step[k].f);
            }
            if (d)
                EndDeferWindowPos(d);
            UpdateWindow(win[P]);
            pump();
            BitBlt(mem, 0, 0, 240, 90, dc, 100, 100, SRCCOPY);
            GdiFlush();
            DWORD sum = 0;
            for (int i = 0; i < 240 * 90 * 3; i++)
                sum = sum * 33 + (bits[i] >> 6);        /* the same with 8 and 16 bits */
            put(step[k].name);
            P1(" %d:", how);
            P1(" %08x", sum);
            end_rec();
        }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, dc);
}

/* A window whose client area changes while the window stays where it is: a
 * menu bar, a title or a scroll bar comes and goes. The upper half was drawn
 * dark red and the lower half red; the runs of each colour down the middle,
 * from the line under a menu bar on, show what went along. */
static void column(void)
{
    HDC dc = GetDC(NULL);
    char last = 0;
    int from = 0;
    int line = GetMenu(win[P]) != NULL;
    POINT o = { 50, -line };
    RECT r;
    ClientToScreen(win[P], &o);
    GetClientRect(win[P], &r);
    for (int y = 0, all = r.bottom + line; y <= all; y++) {
        COLORREF c = y < all ? GetPixel(dc, o.x, o.y + y) : CLR_INVALID;
        char is = '?';
        for (unsigned i = 0; i < sizeof inks / sizeof *inks; i++)
            if (inks[i].c == c)
                is = inks[i].is;
        if (y == all || is != last) {
            if (y) {
                char t[3] = { ' ', last, 0 };
                put(t);
                P1("%d", y - from);
            }
            from = y;
            last = is;
        }
    }
    ReleaseDC(NULL, dc);
}

static void frame_change(const char *what, int step, int back)
{
    HWND h = win[P];
    HMENU bar = CreateMenu();
    RECT r;
    AppendMenuA(bar, MF_STRING, 1, "File");
    painted = 0;
    for (int n = 0; n <= back; n++) {
        static const DWORD part[8] = { 0, WS_CAPTION, WS_VSCROLL, WS_HSCROLL };
        DWORD style = WS_POPUP | WS_VISIBLE | (n ? 0 : part[step]);
        UINT f = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED;
        HDC dc = GetDC(h);
        GetClientRect(h, &r);
        colour(dc, 0, 0, r.right, r.bottom / 2, inks[2].c);
        colour(dc, 0, r.bottom / 2, r.right, r.bottom - r.bottom / 2, inks[3].c);
        ReleaseDC(h, dc);
        ValidateRect(h, NULL);
        put(what);
        put(n ? " goes:" : ":");
        listening = 1;
        if (step == 4)
            SetMenu(h, n ? NULL : bar);
        else if (step == 7) {           /* the scroll bar takes what the window grows by */
            SetWindowLongA(h, GWL_STYLE, WS_POPUP | WS_VISIBLE | (n ? 0 : WS_HSCROLL));
            SetWindowPos(h, NULL, 0, 0, 240, n ? 90 : 90 + GetSystemMetrics(SM_CYHSCROLL), f & ~SWP_NOSIZE);
        } else if (step >= 5)
            SetWindowPos(h, NULL, 0, 0, step == 5 ? 220 : 240, step == 6 ? 80 : 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        else {
            SetWindowLongA(h, GWL_STYLE, (LONG)style);
            SetWindowPos(h, NULL, 0, 0, 0, 0, f);
        }
        put(" |");
        column();
        put(" |");
        UpdateWindow(h);
        pump();
        listening = 0;
        end_rec();
    }
    SetMenu(h, NULL);
    DestroyMenu(bar);
}

static void frames(void)
{
    static const char *const name[] = { "nothing", "title", "vertical bar", "horizontal bar", "menu", "narrower", "lower", "higher with a bar" };
    for (int step = 0; step < 8; step++) {
        unmake();
        win[P] = CreateWindowExA(WS_EX_TOPMOST, cls, "", WS_POPUP | WS_VISIBLE, 100, 100, 240, 90, NULL, NULL, GetModuleHandleA(NULL), NULL);
        pump();
        UpdateWindow(win[P]);
        pump();
        frame_change(name[step], step, (step && step < 5) || step == 7);
    }
}

void test_moves(void)
{
    WNDCLASSA wc = { 0, move_proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)GetStockObject(WHITE_BRUSH), NULL, "MOVETEST" };
    RegisterClassA(&wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpszClassName = "MOVEDRAW";
    RegisterClassA(&wc);
    static const struct { const char *name; const char *cls; DWORD parent, child, sum; } kinds[] = {
        { "clipped parent", "MOVETEST", WS_CLIPCHILDREN, 0, 0xE2D686DE },
        { "clipped parent and children", "MOVETEST", WS_CLIPCHILDREN, WS_CLIPSIBLINGS, 0x333CA610 },
        { "nothing clipped", "MOVETEST", 0, 0, 0xB5B632C2 },
        { "clipped children", "MOVETEST", 0, WS_CLIPSIBLINGS, 0xB38BC083 },
        { "drawn when sized", "MOVEDRAW", WS_CLIPCHILDREN, 0, 0x642665BD },
    };
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++) {
        cls = kinds[i].cls;
        parent_style = kinds[i].parent;
        child_style = kinds[i].child;
        cases();
        group(kinds[i].name, kinds[i].sum);
    }
    static const struct { UINT style; const char *name; DWORD sum; } redraw[] = {
        { 0, "another client area", 0x49BF8BBE }, { CS_HREDRAW, "the same, drawn when wider", 0x1C4345A6 },
        { CS_VREDRAW, "the same, drawn when higher", 0x46C883C1 }, { CS_HREDRAW | CS_VREDRAW, "the same, drawn with either", 0x957C5240 },
    };
    unmake();
    for (unsigned i = 0; i < sizeof redraw / sizeof *redraw; i++) {
        wc.style = redraw[i].style;
        wc.lpszClassName = cls = "MOVEFRAME";
        RegisterClassA(&wc);
        frames();
        unmake();
        UnregisterClassA("MOVEFRAME", wc.hInstance);
        group(redraw[i].name, redraw[i].sum);
    }
    many(WS_CLIPCHILDREN);
    many(0);
    group("a hundred children", 0xF236AFE4);
    unmake();
    UnregisterClassA("MOVETEST", wc.hInstance);
    UnregisterClassA("MOVEDRAW", wc.hInstance);
}

#ifdef ALONE
RECORDS_MAIN("MOVETEST", test_moves)
#endif
