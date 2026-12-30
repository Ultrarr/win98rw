/* SPDX-License-Identifier: GPL-2.0-or-later
 * What a window is told to paint: the update regions, WM_NCPAINT,
 * WM_ERASEBKGND and WM_PAINT after the calls that invalidate, scroll, move
 * and show windows, what a DC is clipped to, and the mouse capture.
 * Every case makes a record. GUITEST compares a checksum of the records of
 * a group with the one of Windows 98 SE. UPDTEST.EXE (ALONE) is only
 * this, for Windows 98 too, where GUITEST does not load, and prints the
 * records. */
#include "guitest.h"
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 272
#include "records.h"

#define N(a) ((int)(sizeof a / sizeof *a))

/* P has the children A, which has the child C, and B, which A overlaps;
 * T lies on P's lower right part and has the child D */
enum { P, A, B, C, T, D, WINDOWS };
static HWND win[WINDOWS];
static int listening;

static const char *name_of(HWND h)
{
    static const char names[WINDOWS][2] = { "P", "A", "B", "C", "T", "D" };
    for (int i = 0; i < WINDOWS; i++)
        if (h && win[i] == h)
            return names[i];
    return h ? "?" : "0";
}

static void put_clip(HDC dc)
{
    RECT r = { 9, 9, 9, 9 };
    P1("%d", GetClipBox(dc, &r));
    put_rect(&r);
}

static LRESULT CALLBACK upd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (listening) {
        const char *what = m == WM_PAINT ? ".paint" : m == WM_NCPAINT ? ".frame" : m == WM_ERASEBKGND ? ".erase" :
                           m == WM_CAPTURECHANGED ? ".capture " : NULL;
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
        } else if (m == WM_NCPAINT)
            put(w ? "*" : "0");
        else if (m == WM_ERASEBKGND)
            put_clip((HDC)w);
        else if (m == WM_CAPTURECHANGED)
            put(name_of((HWND)l));
    }
    if (m == WM_NCHITTEST && GetPropA(h, "through"))
        return HTTRANSPARENT;
    if (m == WM_PAINT) {
        PAINTSTRUCT p;
        BeginPaint(h, &p);
        if (listening) {
            put("[");
            put_rect(&p.rcPaint);
            P1("%d ", p.fErase);
            put_clip(p.hdc);
            put("]");
        }
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND make(const char *cls, DWORD style, int x, int y, int s, HWND parent)
{
    return CreateWindowExA(0, cls, "", WS_VISIBLE | style, x, y, s, s, parent, NULL, GetModuleHandleA(NULL), NULL);
}
static void unmake(void)
{
    listening = 0;
    if (win[P])
        DestroyWindow(win[P]);
    if (win[T])
        DestroyWindow(win[T]);
    for (int i = 0; i < WINDOWS; i++)
        win[i] = NULL;
}
static void make_parent(const char *cls, DWORD parent, DWORD child)
{
    unmake();
    win[P] = make("UPDTEST", WS_POPUP | WS_BORDER | parent, 100, 100, 202, NULL);
    win[A] = make(cls, WS_CHILD | WS_BORDER | child, 20, 20, 62, win[P]);
    win[B] = make(cls, WS_CHILD | WS_BORDER | child, 60, 60, 62, win[P]);
    win[C] = make("UPDTEST", WS_CHILD, 10, 10, 20, win[A]);
    pump();
}
static void make_top(const char *cls)
{
    win[T] = make(cls, WS_POPUP | WS_BORDER, 200, 200, 152, NULL);
    win[D] = make(cls, WS_CHILD, 10, 10, 60, win[T]);
    pump();
}

/* the update regions, then what UpdateWindow sends */
static void state(void)
{
    HRGN g = CreateRectRgn(0, 0, 0, 0);
    put(" |");
    for (int i = 0; i < WINDOWS; i++) {
        RECT r = { -1, -1, -1, -1 };
        if (!win[i])
            continue;
        BOOL some = GetUpdateRect(win[i], &r, FALSE);
        int kind = GetUpdateRgn(win[i], g, FALSE);
        if (some || kind != NULLREGION) {
            put(" ");
            put(name_of(win[i]));
            P1("%d", kind);
            put_region(g);
        }
    }
    DeleteObject(g);
    put(" |");
}
static void update(void)
{
    UpdateWindow(win[P]);
    if (win[T])
        UpdateWindow(win[T]);
}
static void begin(const char *what)
{
    listening = 0;
    update();
    pump();
    put(what);
    put(":");
    listening = 1;
}
static void end(void)
{
    state();
    update();
    listening = 0;
    end_rec();
}

/* ------------------------------------------- invalidating and validating */

static const RECT corner = { 0, 0, 50, 50 }, middle = { 70, 70, 100, 100 }, hole = { 10, 10, 40, 40 };

static void redraw(const char *what, const RECT *r, UINT flags)
{
    begin(what);
    RedrawWindow(win[P], r, NULL, flags);
    put(" >");
    end();
}
static void invalidate(void)
{
#define INV (RDW_INVALIDATE | RDW_ERASE)
    begin("a part, erased");
    InvalidateRect(win[P], &corner, TRUE);
    end();
    begin("a part, another erased");
    InvalidateRect(win[P], &corner, FALSE);
    InvalidateRect(win[P], &middle, TRUE);
    end();
    begin("two parts");
    InvalidateRect(win[P], &corner, FALSE);
    InvalidateRect(win[P], &middle, FALSE);
    end();
    begin("the child A");
    InvalidateRect(win[A], NULL, TRUE);
    end();
    redraw("without children", &corner, INV | RDW_NOCHILDREN);
    redraw("with the frame", &corner, INV | RDW_FRAME);
    redraw("erase now", &corner, INV | RDW_ERASENOW | RDW_FRAME);
    redraw("update now", &corner, INV | RDW_UPDATENOW);
    redraw("update now, all children", &corner, INV | RDW_UPDATENOW | RDW_ALLCHILDREN);
    redraw("internal", NULL, RDW_INTERNALPAINT);
    begin("validated without its children");
    InvalidateRect(win[P], NULL, TRUE);
    RedrawWindow(win[P], NULL, NULL, RDW_VALIDATE | RDW_NOCHILDREN);
    end();
    HRGN g = CreateRectRgn(5, 5, 20, 20), h = CreateRectRgn(30, 5, 50, 12);
    CombineRgn(g, g, h, RGN_OR);
    begin("a region");
    InvalidateRgn(win[P], g, TRUE);
    end();
    DeleteObject(g);
    DeleteObject(h);
    begin("GetUpdateRect erases");
    InvalidateRect(win[P], &hole, TRUE);
    RECT r;
    GetUpdateRect(win[P], &r, TRUE);
    put_rect(&r);
    end();
    begin("the child first");
    InvalidateRect(win[P], NULL, TRUE);
    UpdateWindow(win[A]);
    put(" >");
    end();
    begin("the grandchild, a part of the parent");
    InvalidateRect(win[P], &corner, TRUE);
    UpdateWindow(win[C]);
    put(" >");
    end();
#undef INV
}

/* ------------------------------------------------------------- scrolling */

static void scroll(const char *what, int dx, int dy, const RECT *part, const RECT *before, UINT flags)
{
    HRGN g = CreateRectRgn(0, 0, 0, 0);
    RECT r;
    begin(what);
    if (before)
        InvalidateRect(win[P], before, FALSE);
    P1(" %d", ScrollWindowEx(win[P], dx, dy, part, part, g, &r, flags));
    put_rect(&r);
    put_region(g);
    end();
    DeleteObject(g);
}
static void scrolling(void)
{
    static const RECT part = { 0, 0, 100, 100 };
    scroll("both ways", -10, -5, NULL, NULL, SW_INVALIDATE | SW_ERASE);
    scroll("a part of it", -10, 0, &part, NULL, SW_INVALIDATE);
    scroll("the update region only", -10, 0, NULL, &hole, 0);
    scroll("further than it is high", 0, -300, NULL, NULL, SW_INVALIDATE);
    scroll("with the children", -10, 0, NULL, NULL, SW_INVALIDATE | SW_ERASE | SW_SCROLLCHILDREN);
}

/* ------------------------------------------------- moving and showing */

static void place(const char *what, int i, int x, int y, int cx, int cy, UINT flags)
{
    begin(what);
    SetWindowPos(win[i], NULL, x, y, cx, cy, flags | SWP_NOACTIVATE);
    end();
}
#define MOVE (SWP_NOSIZE | SWP_NOZORDER)
#define SIZE (SWP_NOMOVE | SWP_NOZORDER)
#define STAY (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER)

static void children(void)
{
    begin("hide B");
    ShowWindow(win[B], SW_HIDE);
    end();
    place("move A", A, 25, 30, 0, 0, MOVE);
    place("move A back", A, 20, 20, 0, 0, MOVE);
    place("A smaller", A, 0, 0, 50, 50, SIZE);
    place("A larger", A, 0, 0, 70, 70, SIZE);
    place("A partly out", A, -20, 20, 0, 0, MOVE);
    place("A back in", A, 20, 20, 0, 0, MOVE);
    place("A's frame", A, 0, 0, 0, 0, STAY | SWP_FRAMECHANGED);
}
/* A reaches out of P, C out of A */
static void outside(void)
{
    static const RECT part = { 10, 10, 80, 20 };
    SetWindowPos(win[A], NULL, 150, 160, 100, 100, SWP_NOZORDER);
    SetWindowPos(win[C], NULL, 30, 20, 40, 60, SWP_NOZORDER);
    pump();
    begin("outside: A");
    InvalidateRect(win[A], NULL, TRUE);
    end();
    begin("a part of A");
    InvalidateRect(win[A], &part, TRUE);
    end();
    begin("all with frames");
    RedrawWindow(win[P], NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    end();
    begin("A shown");
    ShowWindow(win[A], SW_HIDE);
    put(" |");
    ShowWindow(win[A], SW_SHOW);
    end();
    begin("P grows over it");
    InvalidateRect(win[A], NULL, TRUE);
    SetWindowPos(win[P], NULL, 0, 0, 260, 270, SIZE | SWP_NOACTIVATE);
    end();
    place("P smaller", P, 0, 0, 202, 202, SIZE);
    begin("A's frame and place");
    RedrawWindow(win[A], NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
    SetWindowPos(win[A], NULL, 0, 0, 0, 0, STAY | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    end();
    place("P partly off the screen", P, -60, -60, 0, 0, MOVE);
    begin("P invalid there");
    InvalidateRect(win[P], NULL, TRUE);
    end();
}
static void tops(void)
{
    place("T moves", T, 210, 205, 0, 0, MOVE);
    place("T moves far", T, 400, 250, 0, 0, MOVE);
    place("T moves back", T, 200, 200, 0, 0, MOVE);
    place("T partly off the screen", T, -50, 200, 0, 0, MOVE);
    place("T on the screen", T, 200, 200, 0, 0, MOVE);
    place("T smaller", T, 0, 0, 140, 130, SIZE);
    begin("P to the top");
    SetWindowPos(win[P], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    end();
    begin("T to the top");
    SetWindowPos(win[T], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    end();
    place("P moves under T", P, 110, 110, 0, 0, MOVE);
    place("P moves back", P, 100, 100, 0, 0, MOVE);
    place("not drawn", T, 210, 210, 0, 0, MOVE | SWP_NOREDRAW);
    place("erased later", T, 205, 205, 0, 0, MOVE | SWP_DEFERERASE);
    begin("T with an update region moves");
    InvalidateRect(win[T], &hole, TRUE);
    SetWindowPos(win[T], NULL, 200, 200, 0, 0, MOVE | SWP_NOACTIVATE);
    end();
    place("T hidden", T, 0, 0, 0, 0, STAY | SWP_HIDEWINDOW);
    place("T shown", T, 0, 0, 0, 0, STAY | SWP_SHOWWINDOW);
}

/* --------------------------------------------------- what a DC draws on */

static void dc_of(const char *what, HWND h, HDC dc)
{
    put(" ");
    put(what);
    if (dc) {
        put_clip(dc);
        ReleaseDC(h, dc);
    } else
        put("none");
}
static void contexts(const char *cls)
{
    static const struct { const char *name; DWORD flags; } kinds[] = {
        { "plain", 0 }, { "cache", DCX_CACHE }, { "clipchildren", DCX_CLIPCHILDREN }, { "clipsiblings", DCX_CLIPSIBLINGS },
        { "parentclip", DCX_PARENTCLIP }, { "window", DCX_WINDOW | DCX_CACHE },
    };
    for (int s = 0; s < 4; s++) {
        make_parent(cls, s & 1 ? WS_CLIPCHILDREN : 0, s & 2 ? WS_CLIPSIBLINGS : 0);
        put(cls);
        P1(" %d:", s);
        dc_of("GetDC", win[A], GetDC(win[A]));
        dc_of("GetWindowDC", win[A], GetWindowDC(win[A]));
        for (int i = 0; i < N(kinds); i++)
            dc_of(kinds[i].name, win[A], GetDCEx(win[A], NULL, kinds[i].flags));
        end_rec();
    }
}

/* --------------------------------------------- the mouse and its capture */

static void at(const char *what, int x, int y)
{
    POINT p = { x, y };
    put(what);
    put(name_of(WindowFromPoint(p)));
    end_rec();
}
static void mouse(void)
{
    listening = 1;
    put("A takes the capture from ");
    put(name_of(SetCapture(win[A])));
    end_rec();
    put("B from ");
    put(name_of(SetCapture(win[B])));
    end_rec();
    put("B again from ");
    put(name_of(SetCapture(win[B])));
    end_rec();
    P1("released %d", ReleaseCapture());
    put(name_of(GetCapture()));
    P1(" again %d", ReleaseCapture());
    end_rec();
    listening = 0;
    at("on A and B ", 170, 170);
    SetPropA(win[A], "through", (HANDLE)1);
    at("A lets through ", 170, 170);
    at("over P ", 125, 125);
    at("over C ", 135, 135);
    RemovePropA(win[A], "through");
}

/* Print into a caller's DC, including a child of a hidden window. */
static int printed;
static LRESULT CALLBACK print_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (printed && (m == WM_PRINT || m == WM_PRINTCLIENT || m == WM_ERASEBKGND)) {
        P2(" %x/%x", m, (unsigned)lp);
        if (m == WM_PRINT) {
            HDC dc = (HDC)wp;
            SetPixel(dc, 0, 0, RGB(255, 0, 0));
            SetPixel(dc, 20, 20, RGB(255, 0, 0));   /* outside the child */
            return 1;
        }
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void print_window(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { 0, print_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "UPDPRINT" };
    RegisterClassA(&wc);
    HWND p = CreateWindowA("UPDPRINT", "", WS_POPUP, 0, 0, 80, 80, NULL, NULL, inst, NULL);
    HWND c = CreateWindowA("UPDPRINT", "", WS_VISIBLE | WS_CHILD, 10, 15, 20, 20, p, NULL, inst, NULL);
    HDC screen = GetDC(NULL), dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 100, 100), old = SelectObject(dc, bitmap);
    ReleaseDC(NULL, screen);
    SetViewportOrgEx(dc, 3, 7, NULL);
    static const UINT flags[] = { 0, PRF_CHECKVISIBLE, PRF_ERASEBKGND, PRF_CHILDREN,
                                  PRF_CLIENT | PRF_CHILDREN, PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND,
                                  PRF_CLIENT | PRF_CHILDREN };
    for (int i = 0; i < N(flags); i++) {
        if (i == N(flags) - 1)
            ShowWindow(c, SW_HIDE);
        PatBlt(dc, -3, -7, 100, 100, BLACKNESS);
        POINT origin;
        P1("print %x", flags[i]);
        printed = 1;
        LRESULT result = DefWindowProcA(p, WM_PRINT, (WPARAM)dc, flags[i]);
        printed = 0;
        GetViewportOrgEx(dc, &origin);
        P1(" result %d", (int)result);
        P2(" origin %d,%d", (int)origin.x, (int)origin.y);
        P2(" pixels %x,%x", (unsigned)GetPixel(dc, 10, 15), (unsigned)GetPixel(dc, 30, 35));
        end_rec();
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    DestroyWindow(p);
    UnregisterClassA("UPDPRINT", inst);
}

void test_updates(void)
{
    static const struct { const char *name; UINT style; } more[] = {
        { "UPDPARENT", CS_PARENTDC }, { "UPDCLASS", CS_CLASSDC }, { "UPDOWN", CS_OWNDC }, { "UPDREDRAW", CS_HREDRAW | CS_VREDRAW },
    };
    WNDCLASSA wc = { 0, upd_proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, "UPDTEST" };
    RegisterClassA(&wc);
    for (int i = 0; i < N(more); i++) {
        wc.style = more[i].style;
        wc.lpszClassName = more[i].name;
        RegisterClassA(&wc);
    }
    for (int i = 0; i < 4; i++) {
        make_parent("UPDTEST", i & 1 ? WS_CLIPCHILDREN : 0, i & 2 ? WS_CLIPSIBLINGS : 0);
        invalidate();
        scrolling();
    }
    group("update regions", 0x7D56523B);
    for (int i = 0; i < 4; i++) {
        make_parent("UPDTEST", i & 1 ? WS_CLIPCHILDREN : 0, i & 2 ? WS_CLIPSIBLINGS : 0);
        children();
        outside();
    }
    group("moving children", 0x6424220E);
    for (int i = 0; i < 3; i++) {
        make_parent("UPDTEST", i == 1 ? WS_CLIPCHILDREN : 0, 0);
        make_top(i == 2 ? "UPDREDRAW" : "UPDTEST");
        tops();
    }
    group("moving top-level windows", 0x345E5EC5);
    contexts("UPDTEST");
    contexts("UPDPARENT");
    contexts("UPDCLASS");
    contexts("UPDOWN");
    group("device contexts", 0x2B2F2F81);
    make_parent("UPDTEST", 0, 0);
    mouse();
    group("mouse capture", 0xFCAF6F10);
    unmake();
    for (int i = 0; i < N(more); i++)
        UnregisterClassA(more[i].name, wc.hInstance);
    UnregisterClassA("UPDTEST", wc.hInstance);
    print_window();
    group("WM_PRINT", 0x4380E7C7);
    pump();
}

#ifdef ALONE
RECORDS_MAIN("UPDTEST", test_updates)
#endif
