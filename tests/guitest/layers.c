/* SPDX-License-Identifier: GPL-2.0-or-later
 * What Age of Empires' setup and game need from windows and bitmaps:
 * transparent siblings, fErase, GrayString, a DIB section's description,
 * the DC's own palette, an edit control on its parent's picture and the
 * cursor under a capture. The expected values are those of Windows 98 SE. */
#include "guitest.h"

static HWND under, over;
static int order[8], norder, erase_flag, erases, cursors;

static LRESULT CALLBACK layer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return erases;                  /* 0, refused: the paint sees fErase */
    if (m == WM_SETCURSOR)
        cursors++;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        if (norder < 8)
            order[norder++] = h == under ? 1 : h == over ? 2 : 3;
        erase_flag = ps.fErase;
        if (h == over)
            r.right = 5;                /* the rest shows the sibling */
        HBRUSH b = CreateSolidBrush(h == over ? RGB(255, 0, 0) : RGB(0, 0, 255));
        FillRect(dc, &r, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_CTLCOLOREDIT) {
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, RGB(0, 0, 0));
        SetBkColor((HDC)wp, RGB(255, 255, 255));
        return (LRESULT)GetStockObject(LTGRAY_BRUSH);
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void transparent_sibling(HWND top)
{
    /* the first child is on top; with WS_EX_TRANSPARENT it paints last */
    over = CreateWindowExA(WS_EX_TRANSPARENT, "layer", "", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 40, 40, top, 0, 0, 0);
    under = CreateWindowExA(0, "layer", "", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 40, 40, top, 0, 0, 0);
    pump();
    norder = 0;
    InvalidateRect(under, NULL, TRUE);
    InvalidateRect(over, NULL, TRUE);
    pump();
    if (norder < 2 || order[0] != 1 || order[norder - 1] != 2)
        fail(266, "a transparent window paints after its sibling");
    HDC dc = GetDC(top);
    check_pixel(266, dc, 2, 20, RGB(255, 0, 0), "a transparent window's own drawing");
    check_pixel(266, dc, 20, 20, RGB(0, 0, 255), "the sibling under a transparent window");
    ReleaseDC(top, dc);
    if (!erase_flag)
        fail(267, "fErase when WM_ERASEBKGND was refused");
    InvalidateRect(under, NULL, FALSE);
    UpdateWindow(under);
    if (!erase_flag)
        fail(267, "fErase stays until the window erases");
    erases = 1;
    InvalidateRect(under, NULL, TRUE);
    UpdateWindow(under);
    if (erase_flag)
        fail(267, "fErase when the window has erased");
    erases = 0;
    RedrawWindow(under, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ERASENOW);
    erases = 1;
    UpdateWindow(under);
    if (!erase_flag)
        fail(267, "RDW_ERASENOW erases before the paint");
    erases = 0;
    DestroyWindow(over);
    DestroyWindow(under);
    over = under = NULL;
}

/* an 8 bpp one has 256 colours, the first three black, blue-grey and white */
static HBITMAP canvas(HDC dc, int bpp, int cx, int cy, void **bits)
{
    static struct { BITMAPINFOHEADER h; DWORD c[256]; } bi;
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = cx;
    bi.h.biHeight = -cy;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bpp;
    if (bpp == 8)
        bi.c[1] = 0x00102030, bi.c[2] = 0x00FFFFFF;
    return CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, bits, NULL, 0);
}

static void descriptions(void)
{
    static const struct { int bpp; DWORD used; } t[] = { { 8, 256 }, { 16, 0 }, { 24, 0 } };
    for (int i = 0; i < 3; i++) {
        void *bits;
        DIBSECTION d;
        HBITMAP b = canvas(NULL, t[i].bpp, 8, 8, &bits);
        d.dsBmih.biClrUsed = d.dsBitfields[0] = d.dsBitfields[1] = d.dsBitfields[2] = 99;
        if (!b || GetObjectA(b, sizeof d, &d) != sizeof d || d.dsBmih.biClrUsed != t[i].used ||
            d.dsBitfields[0] || d.dsBitfields[1] || d.dsBitfields[2])
            fail(268, "GetObject of a DIB section");
        DeleteObject(b);
    }
}

static int ink(const DWORD *px, int n, DWORD colour)
{
    int k = 0;
    for (int i = 0; i < n; i++)
        k += (px[i] & 0xFFFFFF) == colour;
    return k;
}

static BOOL CALLBACK solid(HDC dc, LPARAM lp, int n)
{
    RECT r = { 0, 0, 16, 8 };
    return FillRect(dc, &r, GetStockObject(BLACK_BRUSH)) != 0 && lp == 7 && n == 3;
}

static void gray_string(void)
{
    DWORD *px;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP b = canvas(NULL, 32, 32, 16, (void **)&px);
    HGDIOBJ old = SelectObject(dc, b);
    PatBlt(dc, 0, 0, 32, 16, WHITENESS);
    HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
    /* the callback's black box, every second pixel of it, in the brush */
    if (!GrayStringA(dc, red, solid, 7, 3, 4, 4, 16, 8) || ink(px, 512, 0xFF0000) != 64 || ink(px, 512, 0xFFFFFF) != 448)
        fail(269, "GrayString");
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(b);
    DeleteObject(red);
}

/* a text on the parent's brush: no box of the background colour behind it */
static void edit_background(HWND top)
{
    HWND e = CreateWindowExA(0, "EDIT", "MMMMMMMM", WS_CHILD | WS_VISIBLE | ES_MULTILINE, 0, 0, 100, 40, top, 0, 0, 0);
    UpdateWindow(e);
    HDC dc = GetDC(e);
    int white = 0, black = 0;
    for (int y = 0; y < 30; y++)
        for (int x = 0; x < 60; x++) {
            COLORREF c = GetPixel(dc, x, y);
            white += c == RGB(255, 255, 255);
            black += c == RGB(0, 0, 0);
        }
    ReleaseDC(e, dc);
    DestroyWindow(e);
    if (!black || white)
        fail(270, "an edit control with a transparent background");
}

/* a window with the capture is not asked for a cursor */
static void captured_cursor(HWND top)
{
    POINT p, at = { 60, 60 };
    GetCursorPos(&p);
    ClientToScreen(top, &at);
    SetCapture(top);
    cursors = 0;
    SetCursorPos(at.x, at.y);
    pump();
    SetCursorPos(at.x + 3, at.y);
    pump();
    int held = cursors;
    ReleaseCapture();
    SetCursorPos(at.x + 6, at.y);
    pump();
    int freed = cursors - held;
    SetCursorPos(p.x, p.y);
    pump();
    if (held || !freed)
        fail(271, "WM_SETCURSOR and the capture");
}

void test_layers(void)
{
    static WNDCLASSA c;
    c.lpfnWndProc = layer_proc;
    c.lpszClassName = "layer";
    c.hInstance = GetModuleHandleA(NULL);
    RegisterClassA(&c);
    HWND top = CreateWindowExA(WS_EX_TOPMOST, "layer", "", WS_POPUP | WS_VISIBLE, 40, 40, 120, 120, 0, 0, 0, 0);
    pump();
    transparent_sibling(top);
    descriptions();
    gray_string();
    edit_background(top);
    captured_cursor(top);
    DestroyWindow(top);
    pump();
}
