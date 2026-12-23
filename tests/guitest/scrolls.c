/* SPDX-License-Identifier: GPL-2.0-or-later
 * ScrollDC: what moves, and what it says is to be painted. The update
 * rectangles and the sizes of the regions are those of Windows 98 SE
 * (docs/testing/gd5429.md, "ScrollDC"). */
#include "guitest.h"

#define W 400
#define H 240
#define TILE 9

static COLORREF tile(int x, int y)
{
    static const COLORREF c[] = { RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 0), RGB(0, 255, 255),
                                  RGB(255, 0, 255), RGB(0, 0, 0) };
    return c[(x / TILE * 3 + y / TILE * 5 + x / TILE * (y / TILE) % 4) % 7];
}
static HWND window(int x, int y, int w, int h)
{
    HWND o = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, x, y, w, h, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);
    if (!o)
        fail(215, "a window for ScrollDC");
    SetWindowPos(o, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    pump();
    return o;
}

/* A child wider than its parent's client area paints first: the parent's
 * scroll bar is still drawn (docs/testing/win32.md, "What is painted when"). */
static void wide_child(void)
{
    for (int i = 0; i < 4; i++) {
        HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE | WS_VSCROLL | (i & 1 ? WS_CLIPCHILDREN : 0),
                                 20, 20, 200, 120, NULL, NULL, GetModuleHandleA(NULL), NULL);
        HWND c = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE | (i & 2 ? WS_CLIPSIBLINGS : 0), 0, 0, 200, 20, w, NULL,
                                 GetModuleHandleA(NULL), NULL);
        SetScrollRange(w, SB_VERT, 0, 100, TRUE);
        pump();
        RECT bar = { 200 - GetSystemMetrics(SM_CXVSCROLL), 0, 200, 16 };
        HDC dc = GetWindowDC(w);
        HBRUSH b = CreateSolidBrush(RGB(0, 0, 255));
        FillRect(dc, &bar, b);
        DeleteObject(b);
        RedrawWindow(w, NULL, NULL, RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
        UpdateWindow(c);
        pump();
        int left = 0;
        for (int y = bar.top; y < bar.bottom; y++)
            for (int x = bar.left; x < bar.right; x++)
                left += GetPixel(dc, x, y) == RGB(0, 0, 255);
        ReleaseDC(w, dc);
        DestroyWindow(w);
        if (left) {
            char m[80];
            wsprintfA(m, "the scroll bar beside a wide child, styles %d: %d pixels not drawn", i, left);
            fail(107, m);
        }
    }
    pump();
}

void test_scrolls(void)
{
    static const struct { int dx, dy; RECT s, c, u; int n; } t[] = {    /* an empty rectangle: NULL */
        { 5, 0, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 5, 240}, 360 },
        { 0, -7, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 233, 400, 240}, 600 },
        { 9, 6, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 400, 240}, 1185 },
        { 10, 0, {20, 30, 220, 130}, {0, 0, 0, 0}, {20, 30, 30, 130}, 250 },
        { -10, 4, {20, 30, 220, 130}, {0, 0, 0, 0}, {20, 30, 220, 130}, 440 },
        { 0, 12, {20, 30, 220, 130}, {20, 30, 220, 130}, {20, 30, 220, 42}, 600 },
        { 0, -12, {20, 30, 220, 130}, {50, 10, 150, 90}, {50, 78, 150, 90}, 300 },
        { 30, 20, {0, 0, 0, 0}, {40, 40, 200, 160}, {40, 40, 200, 160}, 1550 },
        { 300, 0, {20, 30, 120, 130}, {0, 0, 0, 0}, {20, 30, 120, 130}, 2500 },
        { 0, 40, {20, 30, 120, 60}, {20, 30, 120, 160}, {20, 30, 120, 60}, 750 },
        { 500, 0, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 400, 240}, 24000 },
        { 0, 0, {20, 30, 120, 60}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0 },
        { 8, 8, {-50, -50, 900, 900}, {0, 0, 0, 0}, {0, 0, 400, 240}, 1264 },
    };
    char m[160];
    HWND w = window(20, 20, W, H), over = NULL;
    HDC dc = GetDC(w);
    for (int i = 0; i < 2 * (int)(sizeof t / sizeof t[0]); i++) {
        int k = i / 2, dx = t[k].dx, dy = t[k].dy, n = 0;
        if (i & 1)                      /* the same with a window over a part */
            over = window(120, 90, 90, 60);
        for (int y = 0; y < H; y += TILE)
            for (int x = 0; x < W; x += TILE) {
                RECT r = { x, y, x + TILE, y + TILE };
                HBRUSH b = CreateSolidBrush(tile(x, y));
                FillRect(dc, &r, b);
                DeleteObject(b);
            }
        RECT u = { -1, -1, -1, -1 };
        HRGN r = CreateRectRgn(1, 2, 3, 4);
        BOOL ok = ScrollDC(dc, dx, dy, IsRectEmpty(&t[k].s) ? NULL : &t[k].s, IsRectEmpty(&t[k].c) ? NULL : &t[k].c, r, &u);
        if (over) {                     /* what it covered has no pixels to compare */
            DestroyWindow(over);
            over = NULL;
        }
        for (int y = 0; y < H; y += 2)
            for (int x = 0; x < W; x += 2)
                n += PtInRegion(r, x, y) != 0;
        if (!ok || (!(i & 1) && (!EqualRect(&u, &t[k].u) || n != t[k].n))) {
            wsprintfA(m, "ScrollDC %d: %d, to paint %ld %ld %ld %ld, %d", k, ok, u.left, u.top, u.right, u.bottom, n);
            fail(215, m);
        }
        /* where nothing is to be painted: moved, or as it was */
        RECT all = { 0, 0, W, H }, from = all, to;
        if (!IsRectEmpty(&t[k].c))
            IntersectRect(&from, &from, &t[k].c);
        RECT lim = from;
        if (!IsRectEmpty(&t[k].s))
            IntersectRect(&from, &from, &t[k].s);
        to = from;
        OffsetRect(&to, dx, dy);
        IntersectRect(&to, &to, &lim);
        for (int y = 1; y < H; y += 7)
            for (int x = 1; x < W; x += 7) {
                POINT p = { x, y };
                if (PtInRegion(r, x, y) || ((i & 1) && x >= 100 && x < 190 && y >= 70 && y < 130))
                    continue;
                int moved = PtInRect(&to, p);
                COLORREF want = moved ? tile(x - dx, y - dy) : tile(x, y), got = GetPixel(dc, x, y);
                if (got != want) {
                    wsprintfA(m, "ScrollDC %d%s at %d,%d: %lx, not %lx", k, i & 1 ? " under a window" : "", x, y, got, want);
                    fail(216, m);
                }
            }
        DeleteObject(r);
        ValidateRect(w, NULL);
    }
    ReleaseDC(w, dc);
    DestroyWindow(w);
    pump();
    wide_child();
}
