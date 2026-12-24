/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long GDI's paths, curves, regions and stretched one-bit bitmaps take,
 * on the screen and on a 32-bit DIB section. Run through scripts/wndgap.sh
 * with PROBE=CURVTIME, on Windows 98 SE from StartUp or WIN.INI. With PHASE
 * each operation is a phase of tools/qprof, counted from 1. */
#include <windows.h>
#include "opphase.h"

static HDC dc, mono;
static HRGN sixty, ell, other;
static HPEN wide;

static const POINT star[5] = { { 150, 5 }, { 210, 190 }, { 20, 70 }, { 280, 70 }, { 90, 190 } };
static const POINT curve[4] = { { 5, 100 }, { 100, -80 }, { 200, 280 }, { 295, 100 } };
static const POINT small[4] = { { 20, 20 }, { 30, 5 }, { 40, 35 }, { 50, 20 } };

static int bezier(void) { return PolyBezier(dc, curve, 4); }
static int bezier_small(void) { return PolyBezier(dc, small, 4); }
static int path(int with_star)
{
    BeginPath(dc);
    if (with_star)
        Polygon(dc, star, 5);
    PolyBezier(dc, curve, 4);
    return EndPath(dc);
}
static int stroke(void) { return path(1) && StrokePath(dc); }
static int stroke_wide(void)
{
    HGDIOBJ o = SelectObject(dc, wide);
    int ok = path(1) && StrokePath(dc);
    SelectObject(dc, o);
    return ok;
}
static int fill_star(void)
{
    BeginPath(dc);
    Polygon(dc, star, 5);
    return EndPath(dc) && FillPath(dc);
}
static int fill_curve(void) { return path(0) && FillPath(dc); }
static int flat(void) { return path(0) && FlattenPath(dc); }
static int polygon(void) { return Polygon(dc, star, 5); }
static int line(void) { return MoveToEx(dc, 20, 0, NULL) && LineTo(dc, 200, 190); }
static int frame(void) { return Rectangle(dc, 10, 10, 60, 40); }
static int ellipse(void) { return Ellipse(dc, 10, 10, 160, 160); }
static int arc(void) { return Arc(dc, 10, 10, 160, 160, 160, 80, 20, 20); }
static int pie(void) { return Pie(dc, 10, 10, 160, 160, 160, 80, 20, 20); }
static int ell_make(void) { return DeleteObject(CreateEllipticRgn(10, 10, 160, 160)); }
static int ell_fill(void) { return FillRgn(dc, ell, GetStockObject(GRAY_BRUSH)); }
static int ell_both(void)
{
    HRGN r = CreateEllipticRgn(10, 10, 160, 160);
    return FillRgn(dc, r, GetStockObject(GRAY_BRUSH)) && DeleteObject(r);
}
static int round_both(void)
{
    HRGN r = CreateRoundRectRgn(10, 10, 160, 160, 30, 30);
    return FillRgn(dc, r, GetStockObject(GRAY_BRUSH)) && DeleteObject(r);
}
static int star_rgn(void) { return DeleteObject(CreatePolygonRgn(star, 5, WINDING)); }
static int combine(void) { return CombineRgn(other, sixty, ell, RGN_XOR); }
static int clipped(void)
{
    SelectClipRgn(dc, sixty);
    int ok = PatBlt(dc, 0, 0, 300, 200, PATCOPY);
    return SelectClipRgn(dc, NULL) && ok;
}
static int mono_blt(void) { return BitBlt(dc, 5, 5, 64, 64, mono, 0, 0, SRCCOPY); }
static int mono_less(void) { return StretchBlt(dc, 5, 5, 32, 32, mono, 0, 0, 64, 64, SRCCOPY); }
static int mono_more(void) { return StretchBlt(dc, 0, 0, 200, 200, mono, 0, 0, 64, 64, SRCCOPY); }
static int mono_twice(void) { return StretchBlt(dc, 0, 0, 128, 128, mono, 0, 0, 64, 64, SRCCOPY); }

static const struct op { const char *name; int n; int (*fn)(void); } ops[] = {
    { "bezier", 100, bezier }, { "bezier-small", 200, bezier_small }, { "stroke", 100, stroke }, { "stroke-wide", 10, stroke_wide },
    { "fill-star", 40, fill_star }, { "fill-curve", 40, fill_curve }, { "flatten", 100, flat }, { "polygon", 40, polygon },
    { "ellipse", 40, ellipse }, { "arc", 40, arc }, { "pie", 20, pie },
    { "line", 200, line }, { "rectangle", 200, frame },
    { "ellrgn", 100, ell_make }, { "ellrgn-fill", 40, ell_fill }, { "ellrgn-both", 40, ell_both }, { "roundrgn-both", 40, round_both },
    { "polyrgn", 40, star_rgn }, { "combine", 100, combine }, { "clip-60", 40, clipped },
    { "mono", 40, mono_blt }, { "mono-half", 40, mono_less }, { "mono-double", 10, mono_twice }, { "mono-triple", 10, mono_more },
};
#define NOPS ((int)(sizeof ops / sizeof ops[0]))

static void run(const char *where)
{
    LARGE_INTEGER a, b, f;
    char line[120];
    QueryPerformanceFrequency(&f);
    for (int i = 0; i < NOPS; i++) {
        int best = 0x7FFFFFFF, ok = 1;
        for (int k = 0; k < 3; k++) {
            Sleep(10);
            QueryPerformanceCounter(&a);
            phase(i + 1);
            for (int j = 0; j < ops[i].n; j++)
                ok &= ops[i].fn() != 0;
            GdiFlush();
            phase(0);
            QueryPerformanceCounter(&b);
            if ((int)(b.QuadPart - a.QuadPart) < best)
                best = (int)(b.QuadPart - a.QuadPart);
        }
        /* for one call */
        wsprintfA(line, "CURVTIME %s %s us=%lu%s\r\n", where, ops[i].name, MulDiv(best, 1000000 / ops[i].n, (int)f.QuadPart), ok ? "" : " FAIL");
        debug_out(line);
    }
}

void WINAPI start(void)
{
    static WORD dots[64 * 4];
    struct { BITMAPINFOHEADER h; } bi;
    void *bits;
    MSG m;
#ifndef PHASE
    Sleep(4000);                                /* the desktop is up */
#endif
    HWND h = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, NULL, NULL, NULL, NULL);
    UpdateWindow(h);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    ZeroMemory(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 300;
    bi.h.biHeight = 200;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 32;
    HDC scr = GetDC(h), mem = CreateCompatibleDC(scr);
    SelectObject(mem, CreateDIBSection(scr, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0));
    for (int i = 0; i < 64 * 4; i++)
        dots[i] = (WORD)(i * 40503u >> 3);
    mono = CreateCompatibleDC(scr);
    SelectObject(mono, CreateBitmap(64, 64, 1, 1, dots));
    sixty = CreateRectRgn(0, 0, 0, 0);
    for (int i = 0; i < 60; i++) {
        HRGN r = CreateRectRgn(i % 10 * 28 + 4, i / 10 * 30 + 4, i % 10 * 28 + 24, i / 10 * 30 + 24);
        CombineRgn(sixty, sixty, r, RGN_OR);
        DeleteObject(r);
    }
    ell = CreateEllipticRgn(10, 10, 160, 160);
    other = CreateRectRgn(0, 0, 0, 0);
    wide = CreatePen(PS_SOLID, 5, RGB(255, 0, 0));
    for (int k = 0; k < 2; k++) {
        dc = k ? mem : scr;
        SelectObject(dc, GetStockObject(LTGRAY_BRUSH));
        run(k ? "dib32" : "screen");
    }
    debug_out("CURVTIME done\r\n");
    ExitProcess(0);
}
