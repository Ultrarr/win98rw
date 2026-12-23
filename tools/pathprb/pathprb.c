/* PATHPRB.EXE - paths, regions, clipping and brush objects on Windows 98
 * and win98rw: what the calls answer, which points GetPath gives, which
 * rectangles a region is made of and what is drawn. Each case logs
 *   PATH <case> <crc32> <text>
 * The log goes to C:\PATHPRB.LOG and to port E9h, the emulator's debug
 * console; with /T to port E9h alone; /A adds the pictures. With /C
 * every case is checked against pathref.h, the checksums of Windows 98
 * SE (and for the known differences those of win98rw), ending
 * "PATHPRB: PASS" or "PATHPRB: FAIL" (docs/cleanroom/paths.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define N 40
#define DEAD 0xdeadbeef

#include "pathref.h"

static HANDLE log_file;
static int all, check, same, known, bad;
static char text[16384];
static int len;
static HDC dc;
static HBITMAP dib_;
static DWORD *px;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    char *p = d;
    const char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static DWORD crc(DWORD c, const void *data, int n)
{
    const BYTE *p = data;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
    }
    return c;
}

/* adds to the case's text */
static void say(const char *f, ...)
{
    char t[512];
    va_list a;
    va_start(a, f);
    wvsprintfA(t, f, a);
    va_end(a);
    int n = lstrlenA(t);
    if (len + n < (int)sizeof text - 1) {
        lstrcpyA(text + len, t);
        len += n;
    }
}

/* the end of a case */
static void end(const char *name)
{
    static char line[sizeof text + 80];
    DWORD c = ~crc(0xFFFFFFFF, text, len);
    wsprintfA(line, "PATH %s %08lx", name, c);
    lstrcatA(line, text);
    note(line);
    len = 0;
    text[0] = 0;
    if (!check)
        return;
    for (unsigned i = 0; i < sizeof refs / sizeof refs[0]; i++)
        if (!lstrcmpA(refs[i].name, name)) {
            if (refs[i].se == c)
                same++;
            else if (refs[i].ours == c)
                known++;
            else
                break;
            return;
        }
    bad++;
    note("PATHPRB: the line above differs from Windows 98");
}

static void last_error(void)
{
    DWORD e = GetLastError();
    if (e == DEAD)
        say("/-");
    else
        say("/%lu", e);
    SetLastError(DEAD);
}

static void answer(const char *what, int r)
{
    DWORD e = GetLastError();
    say(" %s=%d", what, r);
    SetLastError(e);
    last_error();
}

/* a white 40 x 40 picture, black pen, grey brush */
static void begin(void)
{
    SetMapMode(dc, MM_TEXT);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetViewportOrgEx(dc, 0, 0, NULL);
    SelectClipRgn(dc, NULL);
    SelectObject(dc, GetStockObject(BLACK_PEN));
    SelectObject(dc, GetStockObject(LTGRAY_BRUSH));
    SetPolyFillMode(dc, ALTERNATE);
    SetBkMode(dc, OPAQUE);
    SetBkColor(dc, RGB(255, 255, 255));
    SetTextColor(dc, 0);
    SetROP2(dc, R2_COPYPEN);
    MoveToEx(dc, 0, 0, NULL);
    GdiFlush();
    for (int i = 0; i < N * N; i++)
        px[i] = 0xFFFFFF;
    SetLastError(DEAD);
}

static void picture(void)
{
    GdiFlush();
    int ink = 0;
    for (int i = 0; i < N * N; i++) {
        px[i] &= 0xFFFFFF;
        ink += px[i] != 0xFFFFFF;
    }
    if (!ink)
        say(" blank");
    else
        say(" ink=%d:%08lx", ink, ~crc(0xFFFFFFFF, px, N * N * 4));
    if (all && ink)
        for (int y = 0; y < N; y++) {
            char row[N + 2];
            row[0] = ' ';
            for (int x = 0; x < N; x++) {
                DWORD v = px[y * N + x];
                row[x + 1] = v == 0xFFFFFF ? '.' : v == 0 ? '#' : v == 0xC0C0C0 ? '+' : 'o';
            }
            row[N + 1] = 0;
            note(row);
        }
}

static void points(void)
{
    static POINT p[2048];
    static BYTE t[2048];
    int n = GetPath(dc, NULL, NULL, 0);
    say(" n=%d", n);
    if (n <= 0 || n > 2048)
        return;
    int k = GetPath(dc, p, t, n);
    if (k != n)
        say(" got=%d", k);
    for (int i = 0; i < n; i++) {
        int c = t[i] & ~PT_CLOSEFIGURE;
        say(" %c%d,%d%s", c == PT_MOVETO ? 'M' : c == PT_LINETO ? 'L' : c == PT_BEZIERTO ? 'B' : '?', p[i].x, p[i].y,
            t[i] & PT_CLOSEFIGURE ? "c" : "");
    }
}

static void region(HRGN r)
{
    static struct { RGNDATAHEADER h; RECT r[600]; } d;
    RECT b = { 7, 7, 7, 7 };
    if (!r) {
        say(" none");
        return;
    }
    int k = GetRgnBox(r, &b);
    int size = (int)GetRegionData(r, 0, NULL);
    int got = (int)GetRegionData(r, sizeof d, (RGNDATA *)&d);
    say(" %d (%d,%d)-(%d,%d) %d%s:", k, b.left, b.top, b.right, b.bottom, (int)(got - sizeof d.h) / 16, size == got ? "" : "?");
    if (got > (int)sizeof d.h)
        for (DWORD i = 0; i < d.h.nCount && i < 600; i++)
            say(" %d,%d,%d,%d", d.r[i].left, d.r[i].top, d.r[i].right, d.r[i].bottom);
}

static const POINT pts[9] = { { 10, 10 }, { 20, 10 }, { 10, 20 }, { 20, 20 }, { 30, 30 }, { 35, 20 }, { 20, 30 }, { 30, 35 }, { 10, 35 } };
static const POINT star[5] = { { 20, 2 }, { 32, 36 }, { 2, 14 }, { 38, 14 }, { 8, 36 } };

/* the calls on a path, by its state */
static const char *const op_names[] = { "Widen", "Flatten", "Stroke", "Fill", "StrokeFill", "SelectClip", "ToRegion",
                                        "End", "Close", "Get", "Abort", "GetSmall" };
static int op(int i)
{
    switch (i) {
    case 0: return WidenPath(dc);
    case 1: return FlattenPath(dc);
    case 2: return StrokePath(dc);
    case 3: return FillPath(dc);
    case 4: return StrokeAndFillPath(dc);
    case 5: return SelectClipPath(dc, RGN_COPY);
    case 6: { HRGN r = PathToRegion(dc); DWORD e = GetLastError(); if (r) DeleteObject(r); SetLastError(e); return r != NULL; }
    case 7: return EndPath(dc);
    case 8: return CloseFigure(dc);
    case 9: return GetPath(dc, NULL, NULL, 0);
    case 10: return AbortPath(dc);
    case 11: { POINT p[2]; BYTE t[2]; return GetPath(dc, p, t, 2); }
    }
    return 0;
}

static void states(void)
{
    static const char *const s[] = { "no-path", "open-empty", "open-moved", "open", "closed-empty", "closed-moved", "closed-line", "closed" };
    for (int k = 0; k < 8; k++)
        for (int i = 0; i < 12; i++) {
            char n[40];
            begin();
            AbortPath(dc);
            if (k) {
                BeginPath(dc);
                if (k == 2 || k == 5)
                    MoveToEx(dc, 5, 6, NULL);
                if (k == 6) {
                    MoveToEx(dc, 5, 6, NULL);
                    LineTo(dc, 30, 6);
                }
                if (k == 3 || k == 7)
                    Polygon(dc, star, 5);
                if (k > 3)
                    EndPath(dc);
            }
            SetLastError(DEAD);
            answer(op_names[i], op(i));
            answer("then", GetPath(dc, NULL, NULL, 0));
            answer("end", EndPath(dc));
            answer("size", GetPath(dc, NULL, NULL, 0));
            RECT c;
            int r = GetClipBox(dc, &c);
            say(" clip %d %d,%d,%d,%d", r, c.left, c.top, c.right, c.bottom);
            AbortPath(dc);
            picture();
            wsprintfA(n, "%s-%s", s[k], op_names[i]);
            end(n);
        }
    begin();
    answer("Begin", BeginPath(dc));
    LineTo(dc, 10, 10);
    SetLastError(DEAD);
    answer("Begin", BeginPath(dc));
    LineTo(dc, 20, 20);
    int saved = SaveDC(dc);
    SetLastError(DEAD);
    LineTo(dc, 30, 5);
    answer("End", EndPath(dc));
    points();
    RestoreDC(dc, saved);
    SetLastError(DEAD);
    answer("End", EndPath(dc));
    points();
    saved = SaveDC(dc);
    AbortPath(dc);
    answer("aborted", GetPath(dc, NULL, NULL, 0));
    RestoreDC(dc, saved);
    points();
    saved = SaveDC(dc);
    BeginPath(dc);
    RestoreDC(dc, saved);
    points();
    saved = SaveDC(dc);
    StrokePath(dc);
    RestoreDC(dc, saved);
    points();
    AbortPath(dc);
    picture();
    end("save");
    begin();
    BeginPath(dc);
    LineTo(dc, 10, 10);
    HGDIOBJ old = SelectObject(dc, GetStockObject(NULL_PEN));
    say(" pen=%d", old != NULL);
    HBITMAP other = CreateBitmap(8, 8, 1, 1, NULL);
    old = SelectObject(dc, other);
    LineTo(dc, 20, 5);
    SelectObject(dc, old);
    SetLastError(DEAD);
    answer("End", EndPath(dc));
    points();
    AbortPath(dc);
    DeleteObject(other);
    end("bitmap");
}

static const char *const fn_names[] = {
    "none", "LineTo", "MoveMove", "Polyline", "PolylineTo", "PolyPolyline", "Polygon", "PolyPolygon", "PolyBezier", "PolyBezierTo",
    "PolyDraw", "Arc", "ArcTo", "AngleArc", "Chord", "Pie", "Ellipse", "Rectangle", "RoundRect", "SetPixel", "PatBlt",
    "BitBlt", "FillRect", "FrameRect", "FillRgn", "FloodFill", "CloseFigure", "CloseMove", "CloseTwice", "Polygon1", "Polyline1",
    "PolylineTo0", "PolyBezierBad", "SetDIBits", "InvertRect", "LineZero" };
#define FNS ((int)(sizeof fn_names / sizeof fn_names[0]))

static int fn(int i)
{
    static const DWORD pc[2] = { 4, 5 };
    static const INT gc[2] = { 4, 5 };
    static const BYTE ty[9] = { PT_MOVETO, PT_LINETO, PT_BEZIERTO, PT_BEZIERTO, PT_BEZIERTO, PT_LINETO,
                                PT_LINETO | PT_CLOSEFIGURE, PT_MOVETO, PT_LINETO };
    static const RECT rc = { 8, 9, 30, 25 };
    HBRUSH gray = GetStockObject(GRAY_BRUSH);
    int r;
    switch (i) {
    case 1: return LineTo(dc, 30, 12);
    case 2: MoveToEx(dc, 9, 9, NULL); return MoveToEx(dc, 11, 12, NULL);
    case 3: return Polyline(dc, pts, 4);
    case 4: return PolylineTo(dc, pts, 4);
    case 5: return PolyPolyline(dc, pts, pc, 2);
    case 6: return Polygon(dc, pts, 4);
    case 7: return PolyPolygon(dc, pts, gc, 2);
    case 8: return PolyBezier(dc, pts, 7);
    case 9: return PolyBezierTo(dc, pts, 6);
    case 10: return PolyDraw(dc, pts, ty, 9);
    case 11: return Arc(dc, 5, 5, 35, 30, 35, 10, 5, 12);
    case 12: return ArcTo(dc, 5, 5, 35, 30, 35, 10, 5, 12);
    case 13: return AngleArc(dc, 20, 20, 12, 30.0f, 200.0f);
    case 14: return Chord(dc, 5, 5, 35, 30, 35, 10, 5, 12);
    case 15: return Pie(dc, 5, 5, 35, 30, 35, 10, 5, 12);
    case 16: return Ellipse(dc, 5, 5, 35, 30);
    case 17: return Rectangle(dc, 5, 5, 35, 30);
    case 18: return RoundRect(dc, 5, 5, 35, 30, 10, 8);
    case 19: return (int)SetPixel(dc, 10, 10, 0);
    case 20: return PatBlt(dc, 8, 9, 20, 10, PATCOPY);
    case 21: return BitBlt(dc, 8, 9, 20, 10, dc, 0, 0, BLACKNESS);
    case 22: return FillRect(dc, &rc, gray) != 0;
    case 23: return FrameRect(dc, &rc, gray) != 0;
    case 24: { HRGN g = CreateRectRgn(8, 9, 30, 25); r = FillRgn(dc, g, gray); DWORD e = GetLastError(); DeleteObject(g); SetLastError(e); return r; }
    case 25: return ExtFloodFill(dc, 3, 3, 0xFFFFFF, FLOODFILLSURFACE);
    case 26: LineTo(dc, 20, 5); LineTo(dc, 20, 20); return CloseFigure(dc);
    case 27: LineTo(dc, 20, 5); LineTo(dc, 20, 20); r = CloseFigure(dc); MoveToEx(dc, 3, 30, NULL); return r;
    case 28: LineTo(dc, 20, 5); LineTo(dc, 20, 20); CloseFigure(dc); return CloseFigure(dc);
    case 29: return Polygon(dc, pts, 1);
    case 30: return Polyline(dc, pts, 1);
    case 31: return PolylineTo(dc, pts, 0);
    case 32: return PolyBezier(dc, pts, 6);
    case 33: {
        BITMAPINFO bi;
        DWORD c[16];
        memset(&bi, 0, sizeof bi);
        memset(c, 0x40, sizeof c);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = bi.bmiHeader.biHeight = 4;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        return SetDIBitsToDevice(dc, 10, 10, 4, 4, 0, 0, 0, 4, c, &bi, DIB_RGB_COLORS);
    }
    case 34: return InvertRect(dc, &rc) != 0;
    case 35: return LineTo(dc, 5, 6);
    }
    return 1;
}

static void mapping(int m)
{
    if (m == 1)
        SetViewportOrgEx(dc, 3, 2, NULL);
    if (m == 2) {
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 40, 40, NULL);
        SetViewportExtEx(dc, 60, -30, NULL);
        SetViewportOrgEx(dc, 0, 38, NULL);
    }
}

static void functions(void)
{
    static const char *const ms[] = { "", "-origin", "-scaled" };
    char n[60];
    POINT c;
    for (int m = 0; m < 3; m++)
        for (int i = 0; i < FNS; i++) {
            begin();
            mapping(m);
            BeginPath(dc);
            MoveToEx(dc, 5, 6, NULL);
            SetLastError(DEAD);
            answer("ret", fn(i));
            GetCurrentPositionEx(dc, &c);
            say(" at %d,%d", c.x, c.y);
            picture();
            LineTo(dc, 30, 33);
            EndPath(dc);
            points();
            AbortPath(dc);
            wsprintfA(n, "in-%s%s", fn_names[i], ms[m]);
            end(n);
        }
    for (int i = 1; i < FNS; i++) {             /* without a MoveTo */
        begin();
        MoveToEx(dc, 5, 6, NULL);
        BeginPath(dc);
        SetLastError(DEAD);
        fn(i);
        EndPath(dc);
        points();
        AbortPath(dc);
        wsprintfA(n, "first-%s", fn_names[i]);
        end(n);
    }
    for (int i = 1; i < FNS; i++) {             /* outside a path */
        begin();
        MoveToEx(dc, 5, 6, NULL);
        SetLastError(DEAD);
        answer("ret", fn(i));
        GetCurrentPositionEx(dc, &c);
        say(" at %d,%d", c.x, c.y);
        picture();
        wsprintfA(n, "out-%s", fn_names[i]);
        end(n);
    }
}

/* the figures the paths below are made of */
static const char *const fig_names[] = { "line", "corner", "star", "bezier", "beziers", "closed-bezier", "two", "steep", "dot", "polybezier-open" };
static void figure(int f)
{
    static const POINT b1[4] = { { 3, 30 }, { 5, 2 }, { 30, 2 }, { 36, 34 } };
    static const POINT b2[7] = { { 3, 20 }, { 10, 2 }, { 15, 2 }, { 20, 20 }, { 25, 38 }, { 30, 38 }, { 37, 20 } };
    static const POINT sq[4] = { { 12, 12 }, { 28, 12 }, { 28, 28 }, { 12, 28 } }, out[4] = { { 5, 5 }, { 35, 5 }, { 35, 35 }, { 5, 35 } };
    BeginPath(dc);
    switch (f) {
    case 0: MoveToEx(dc, 6, 8, NULL); LineTo(dc, 33, 20); break;
    case 1: MoveToEx(dc, 6, 8, NULL); LineTo(dc, 33, 12); LineTo(dc, 12, 33); break;
    case 2: Polygon(dc, star, 5); break;
    case 3: PolyBezier(dc, b1, 4); break;
    case 4: PolyBezier(dc, b2, 7); break;
    case 5: PolyBezier(dc, b1, 4); CloseFigure(dc); break;
    case 6: Polygon(dc, out, 4); Polygon(dc, sq, 4); break;
    case 7: MoveToEx(dc, 20, 5, NULL); LineTo(dc, 23, 35); LineTo(dc, 23, 10); break;
    case 8: MoveToEx(dc, 20, 20, NULL); LineTo(dc, 20, 20); break;
    case 9: PolyBezier(dc, b2, 4); LineTo(dc, 35, 5); break;
    }
    EndPath(dc);
}

static void uses(void)
{
    static const struct { const char *n; DWORD style; int w; } pens[] = {
        { "p0", PS_SOLID, 0 }, { "p1", PS_SOLID, 1 }, { "p2", PS_SOLID, 2 }, { "p3", PS_SOLID, 3 }, { "p5", PS_SOLID, 5 }, { "p10", PS_SOLID, 10 },
        { "g6flat-miter", PS_GEOMETRIC | PS_ENDCAP_FLAT | PS_JOIN_MITER, 6 }, { "g6square-bevel", PS_GEOMETRIC | PS_ENDCAP_SQUARE | PS_JOIN_BEVEL, 6 },
        { "g6round", PS_GEOMETRIC, 6 }, { "g1", PS_GEOMETRIC, 1 }, { "null", PS_NULL, 0 } };
    char n[60];
    for (int f = 0; f < 10; f++) {
        for (int m = 0; m < 3; m += 2) {
            begin();
            mapping(m);
            figure(f);
            points();
            SetLastError(DEAD);
            answer("Flatten", FlattenPath(dc));
            points();
            AbortPath(dc);
            wsprintfA(n, "flatten-%s%s", fig_names[f], m ? "-scaled" : "");
            end(n);
        }
        for (int w = 0; w < 11; w++) {
            LOGBRUSH lb = { BS_SOLID, 0, 0 };
            HPEN p = pens[w].style & PS_GEOMETRIC ? ExtCreatePen(pens[w].style, pens[w].w, &lb, 0, NULL) : CreatePen(pens[w].style, pens[w].w, 0);
            begin();
            SelectObject(dc, p);
            figure(f);
            SetLastError(DEAD);
            answer("Widen", WidenPath(dc));
            points();
            AbortPath(dc);
            wsprintfA(n, "widen-%s-%s", fig_names[f], pens[w].n);
            end(n);
            begin();
            SelectObject(dc, p);
            figure(f);
            answer("Stroke", StrokePath(dc));
            picture();
            wsprintfA(n, "stroke-%s-%s", fig_names[f], pens[w].n);
            end(n);
            if (w == 5) {
                begin();
                SelectObject(dc, p);
                figure(f);
                WidenPath(dc);
                FillPath(dc);
                picture();
                wsprintfA(n, "widen-fill-%s-%s", fig_names[f], pens[w].n);
                end(n);
            }
            SelectObject(dc, GetStockObject(BLACK_PEN));
            DeleteObject(p);
        }
        for (int m = ALTERNATE; m <= WINDING; m++) {
            begin();
            SetPolyFillMode(dc, m);
            figure(f);
            answer("Fill", FillPath(dc));
            picture();
            figure(f);
            answer("StrokeFill", StrokeAndFillPath(dc));
            picture();
            figure(f);
            HRGN r = PathToRegion(dc);
            region(r);
            DeleteObject(r);
            figure(f);
            SetLastError(DEAD);
            answer("SelectClip", SelectClipPath(dc, RGN_COPY));
            RECT c;
            int k = GetClipBox(dc, &c);
            say(" clip %d %d,%d,%d,%d", k, c.left, c.top, c.right, c.bottom);
            wsprintfA(n, "use-%s-%s", fig_names[f], m == WINDING ? "winding" : "alternate");
            end(n);
        }
    }
    for (int mode = 0; mode < 7; mode++) {      /* a path and a clip region */
        begin();
        IntersectClipRect(dc, 10, 10, 50, 50);
        figure(6);
        SetLastError(DEAD);
        answer("SelectClip", SelectClipPath(dc, mode));
        HRGN r = CreateRectRgn(0, 0, 0, 0);
        answer("Get", GetClipRgn(dc, r));
        region(r);
        DeleteObject(r);
        SelectClipRgn(dc, NULL);
        wsprintfA(n, "clip-path-%d", mode);
        end(n);
    }
}

static void regions(void)
{
    static const int e[][4] = { { 0, 0, 10, 10 }, { 0, 0, 11, 11 }, { 3, 4, 40, 23 }, { 0, 0, 1, 1 }, { 0, 0, 2, 2 }, { 0, 0, 3, 3 }, { 0, 0, 4, 5 },
                                { 0, 0, 5, 40 }, { 20, 20, 2, 5 }, { 0, 0, 100, 100 }, { 5, 5, 5, 20 }, { 0, 0, 7, 2 } };
    static const int q[][6] = { { 0, 0, 40, 30, 10, 10 }, { 0, 0, 40, 30, 9, 13 }, { 0, 0, 40, 30, 0, 10 }, { 0, 0, 40, 30, 80, 80 },
                                { 0, 0, 40, 30, -10, 8 }, { 0, 0, 20, 20, 20, 20 }, { 30, 30, 5, 9, 6, 6 }, { 0, 0, 40, 30, 1, 1 }, { 0, 0, 40, 30, 3, 3 } };
    char n[60];
    for (int i = 0; i < 12; i++) {
        HRGN r = CreateEllipticRgn(e[i][0], e[i][1], e[i][2], e[i][3]);
        region(r);
        begin();
        FillRgn(dc, r, GetStockObject(BLACK_BRUSH));
        picture();
        begin();
        FrameRgn(dc, r, GetStockObject(BLACK_BRUSH), 2, 1);
        picture();
        DeleteObject(r);
        wsprintfA(n, "elliptic-%d", i);
        end(n);
    }
    for (int i = 0; i < 9; i++) {
        HRGN r = CreateRoundRectRgn(q[i][0], q[i][1], q[i][2], q[i][3], q[i][4], q[i][5]);
        region(r);
        DeleteObject(r);
        wsprintfA(n, "round-%d", i);
        end(n);
    }
    static const POINT z[3][3] = { { { 0, 0 }, { 0, 0 }, { 0, 0 } }, { { 1, 0 }, { 11, 0 }, { 21, 0 } }, { { 0, 0 }, { 1, 0 }, { 0, (LONG)0x80000000 } } };
    static const POINT more[][5] = { { { 0, 0 }, { 30, 7 }, { 12, 33 }, { 0, 0 }, { 0, 0 } }, { { 5, 5 }, { 5, 25 }, { 25, 25 }, { 25, 5 }, { 5, 5 } },
                                     { { 0, 0 }, { 40, 3 }, { 39, 5 }, { 1, 2 }, { 0, 0 } }, { { -5, -7 }, { 3, 20 }, { 1, -9 }, { -20, 4 }, { 9, 9 } },
                                     { { 0, 0 }, { 0, 0x7FFF }, { 5, 0x7FFF }, { 5, 0 }, { 0, 0 } }, { { 0, 0 }, { 40000, 0 }, { 40000, 5 }, { 0, 5 }, { 0, 0 } } };
    for (int i = 0; i < 3; i++) {
        INT c = 3;
        region(CreatePolyPolygonRgn(z[i], &c, 1, ALTERNATE));
        wsprintfA(n, "empty-polygon-%d", i);
        end(n);
    }
    for (int i = 0; i < 6; i++)
        for (int m = ALTERNATE; m <= WINDING; m++) {
            region(CreatePolygonRgn(more[i], 5, m));
            wsprintfA(n, "polygon-%d-%d", i, m);
            end(n);
        }
    region(CreatePolygonRgn(star, 5, ALTERNATE));
    end("star-alternate");
    region(CreatePolygonRgn(star, 5, WINDING));
    end("star-winding");
    for (int i = 0; i < 4; i++) {
        SetLastError(DEAD);
        static const INT few[] = { 2, 1, 0, 3 };
        HRGN r = i == 3 ? CreatePolygonRgn(star, 3, 7) : CreatePolygonRgn(star, few[i], ALTERNATE);
        answer("made", r != NULL);
        region(r);
        wsprintfA(n, "polygon-few-%d", i);
        end(n);
    }
    /* ExtCreateRegion */
    struct { RGNDATAHEADER h; RECT r[3]; } d;
    for (int i = 0; i < 10; i++) {
        memset(&d, 0, sizeof d);
        d.h.dwSize = sizeof d.h;
        d.h.iType = RDH_RECTANGLES;
        d.h.nCount = 2;
        d.h.nRgnSize = 0;
        SetRect(&d.r[0], 5, 5, 20, 20);
        SetRect(&d.r[1], 10, 15, 30, 30);
        SetRect(&d.r[2], 12, 0, 14, 40);
        DWORD size = sizeof d.h + 2 * sizeof(RECT);
        XFORM x = { 2, 0, 0, 3, 4, 5 };
        XFORM *xp = NULL;
        const RGNDATA *data = (RGNDATA *)&d;
        switch (i) {
        case 1: d.h.iType = 0; break;
        case 2: d.h.nCount = 0; break;
        case 3: d.h.nCount = 3; break;                              /* more than size says */
        case 4: d.h.dwSize = sizeof d.h + 1; break;
        case 5: d.h.dwSize = 0; break;
        case 6: SetRect(&d.r[0], 20, 20, 5, 5); break;
        case 7: SetRect(&d.r[0], 5, 5, 5, 20); break;
        case 8: xp = &x; break;
        case 9: data = NULL; break;
        }
        SetLastError(DEAD);
        HRGN r = ExtCreateRegion(xp, size, data);
        answer("made", r != NULL);
        region(r);
        DeleteObject(r);
        wsprintfA(n, "extcreate-%d", i);
        end(n);
    }
}

static void clip_state(HDC h)
{
    HRGN r = CreateRectRgn(1, 2, 3, 4);
    RECT b = { 9, 9, 9, 9 };
    int k = GetClipBox(h, &b);
    say(" box %d %d,%d,%d,%d", k, b.left, b.top, b.right, b.bottom);
    SetLastError(DEAD);
    answer("clip", GetClipRgn(h, r));
    region(r);
    DeleteObject(r);
}

static void clipping_on(const char *name, HDC h, int window)
{
    char n[60];
    HRGN empty = CreateRectRgn(0, 0, 0, 0), some = CreateRectRgn(5, 6, 25, 30), far_ = CreateRectRgn(2000, 2000, 2010, 2010);
    HRGN set[4] = { NULL, empty, some, far_ };
    static const char *const sn[] = { "null", "empty", "some", "far" };
    for (int had = 0; had < 2; had++)
        for (int i = 0; i < 4; i++)
            for (int mode = 0; mode < 7; mode++) {
                SelectClipRgn(h, NULL);
                if (had)
                    IntersectClipRect(h, 10, 10, 35, 35);
                SetLastError(DEAD);
                answer("ret", ExtSelectClipRgn(h, set[i], mode));
                clip_state(h);
                wsprintfA(n, "%s-%s-%s-%d", name, had ? "had" : "none", sn[i], mode);
                end(n);
            }
    SelectClipRgn(h, NULL);
    for (int i = 0; i < 12; i++) {
        SelectClipRgn(h, NULL);
        if (i & 1)
            IntersectClipRect(h, 10, 10, 35, 35);
        SetLastError(DEAD);
        switch (i / 2) {
        case 0: answer("IntersectClipRect", IntersectClipRect(h, 0, 0, 0, 0)); break;
        case 1: answer("IntersectClipRect", IntersectClipRect(h, 30, 30, 5, 5)); break;
        case 2: answer("ExcludeClipRect", ExcludeClipRect(h, 12, 12, 20, 20)); break;
        case 3: answer("ExcludeClipRect", ExcludeClipRect(h, 0, 0, 0, 0)); break;
        case 4: answer("OffsetClipRgn", OffsetClipRgn(h, 3, 4)); break;
        case 5: answer("SelectClipRgn", SelectClipRgn(h, empty)); break;
        }
        clip_state(h);
        RECT v[4] = { { 12, 12, 15, 15 }, { 15, 15, 12, 12 }, { 12, 12, 12, 15 }, { 40, 40, 100, 100 } };
        for (int k = 0; k < 4; k++)
            answer("RectVisible", RectVisible(h, &v[k]) != 0);
        answer("PtVisible", PtVisible(h, 14, 14));
        answer("PtVisible", PtVisible(h, 0, 0));
        wsprintfA(n, "%s-op-%d", name, i);
        end(n);
    }
    SelectClipRgn(h, NULL);
    POINT o;
    SetViewportOrgEx(h, 7, 5, &o);
    IntersectClipRect(h, 1, 1, 20, 20);
    clip_state(h);
    SetViewportOrgEx(h, 0, 0, NULL);
    clip_state(h);
    int s = SaveDC(h);
    SelectClipRgn(h, NULL);
    RestoreDC(h, s);
    clip_state(h);
    SelectClipRgn(h, NULL);
    SetViewportOrgEx(h, o.x, o.y, NULL);
    wsprintfA(n, "%s-origin", name);
    end(n);
    if (!window) {
        for (int i = 0; i < 6; i++)
            for (int had = 0; had < 2; had++) {
                SelectClipRgn(h, NULL);
                if (had)
                    IntersectClipRect(h, 10, 10, 35, 35);
                HRGN r = CreateRectRgn(1, 2, 3, 4);
                SetLastError(DEAD);
                answer("GetRandomRgn", GetRandomRgn(h, r, i));
                region(r);
                DeleteObject(r);
                wsprintfA(n, "%s-random-%d-%s", name, i, had ? "had" : "none");
                end(n);
            }
        SelectClipRgn(h, NULL);
    }
    DeleteObject(empty);
    DeleteObject(some);
    DeleteObject(far_);
}

static void clipping(void)
{
    HDC m = CreateCompatibleDC(NULL);
    clipping_on("mem", m, 0);
    HBITMAP b = CreateBitmap(50, 60, 1, 1, NULL);
    HRGN r = CreateRectRgn(0, 0, 0, 0);
    ExtSelectClipRgn(m, r, RGN_DIFF);           /* a clip region of the old bitmap's size */
    SelectObject(m, b);
    clip_state(m);
    end("mem-then-bitmap");
    clipping_on("bitmap", m, 0);
    ExtSelectClipRgn(m, r, RGN_DIFF);
    clip_state(m);
    end("bitmap-diff");
    answer("bad", GetClipRgn(NULL, r));
    answer("bad", GetClipRgn(m, NULL));
    answer("bad", GetClipRgn(m, (HRGN)(ULONG_PTR)0xBAD0));
    answer("bad", SelectClipRgn(m, (HRGN)(ULONG_PTR)0xBAD0));
    answer("bad", SelectClipRgn(NULL, r));
    answer("bad", ExtSelectClipRgn(m, (HRGN)b, RGN_COPY));
    answer("bad", GetRandomRgn(NULL, r, 4));
    answer("bad", GetRandomRgn(m, NULL, 4));
    clip_state(m);
    end("bad-handles");
    DeleteDC(m);
    DeleteObject(b);
    DeleteObject(r);
    HWND w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE, 60, 50, 100, 80, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);
    MSG g;
    for (int i = 0; i < 20; i++) {
        while (PeekMessageA(&g, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&g);
        Sleep(20);
    }
    HDC h = GetDC(w);
    clipping_on("window", h, 0);
    ReleaseDC(w, h);
    DestroyWindow(w);
}

static void show_brush(const char *how, HBRUSH b, const void *given, const void *also)
{
    LOGBRUSH l;
    say(" %s", how);
    if (!b) {
        last_error();
        say(":none");
        return;
    }
    memset(&l, 0x55, sizeof l);
    int n = GetObjectA(b, sizeof l, &l);
    say(":%d,%u,%lx,", n, l.lbStyle, l.lbColor);
    if (given && l.lbHatch == (ULONG_PTR)given)
        say("given");
    else if (also && l.lbHatch == (ULONG_PTR)also)
        say("also");
    else if (l.lbHatch > 0x20)
        say("other");
    else
        say("%d", (int)l.lbHatch);
}

static void try_brush(const char *name, HBRUSH b, const void *given, const void *also)
{
    show_brush("brush", b, given, also);
    begin();
    if (b) {
        SelectObject(dc, b);
        PatBlt(dc, 0, 0, N, N, PATCOPY);
        say(" %06lx %06lx %06lx %06lx", px[0] & 0xFFFFFF, px[1] & 0xFFFFFF, px[N] & 0xFFFFFF, px[N * 9 + 9] & 0xFFFFFF);
        picture();
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        DeleteObject(b);
    }
    end(name);
}

static void brushes(void)
{
    static struct { BITMAPINFOHEADER h; DWORD c[256]; BYTE bits[32 * 32 * 4]; } d;
    char n[60];
    for (int i = 0; i <= BLACK_PEN; i++) {
        if (i <= NULL_BRUSH) {
            show_brush("stock", GetStockObject(i), NULL, NULL);
            say(" size=%d", GetObjectA(GetStockObject(i), 0, NULL));
        }
    }
    static const COLORREF cs[] = { RGB(255, 255, 255), RGB(192, 192, 192), RGB(128, 128, 128), RGB(64, 64, 64), 0, RGB(0, 0, 255), 0x01000005, 0x02123456, 0xFF123456 };
    for (int i = 0; i < 9; i++) {
        HBRUSH b = CreateSolidBrush(cs[i]);
        show_brush("solid", b, NULL, NULL);
        int st = -1;
        for (int k = 0; k <= NULL_BRUSH; k++)
            if (b == GetStockObject(k))
                st = k;
        say(" stock=%d", st);
        LOGBRUSH l;
        memset(&l, 0x55, sizeof l);
        say(" part=%d", GetObjectA(b, 5, &l));
        say(":%x,%lx", l.lbStyle, l.lbColor);
        DeleteObject(b);
        say(" deleted=%d", GetObjectA(b, sizeof l, &l));
    }
    end("solid-objects");
    for (int s = 0; s < 12; s++) {
        for (int k = 0; k < 2; k++) {
            HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof d);
            HBITMAP bm = CreateBitmap(8, 8, 1, 1, "\x01\0\x02\0\x04\0\x08\0\x10\0\x20\0\x40\0\x81\0");
            memset(&d, 0, sizeof d);
            d.h.biSize = sizeof d.h;
            d.h.biWidth = d.h.biHeight = 8;
            d.h.biPlanes = 1;
            d.h.biBitCount = 8;
            for (int i = 0; i < 256; i++)
                d.c[i] = (DWORD)i * 0x010203;
            for (int i = 0; i < 64; i++)
                d.bits[i] = (BYTE)(i * 3);
            CopyMemory(GlobalLock(mem), &d, sizeof d);
            void *locked = GlobalLock(mem);
            LOGBRUSH l = { (UINT)s, s == BS_SOLID || s == BS_HATCHED || s == BS_NULL ? RGB(10, 200, 30) : DIB_RGB_COLORS, 0 };
            const void *given = NULL, *also = NULL;
            if (s == BS_HATCHED)
                l.lbHatch = 3;
            else if (k == 0 && s != BS_DIBPATTERNPT)
                l.lbHatch = (ULONG_PTR)(given = s == BS_DIBPATTERN || s == BS_DIBPATTERN8X8 ? (void *)mem : (void *)bm), also = locked;
            else if (k == 0 || s == BS_DIBPATTERNPT)
                l.lbHatch = (ULONG_PTR)(given = &d);
            else
                l.lbHatch = (ULONG_PTR)(given = bm);
            SetLastError(DEAD);
            HBRUSH b = CreateBrushIndirect(&l);
            wsprintfA(n, "indirect-%d-%s", s, k ? "bitmap" : "own");
            try_brush(n, b, given, also);
            DeleteObject(bm);
            GlobalUnlock(mem);
            GlobalUnlock(mem);
            GlobalFree(mem);
        }
    }
    for (int u = 0; u < 5; u++)
        for (int bpp = 1; bpp <= 32; bpp = bpp == 1 ? 4 : bpp == 4 ? 8 : bpp == 8 ? 16 : bpp == 16 ? 24 : bpp + 8) {
            memset(&d, 0, sizeof d);
            d.h.biSize = sizeof d.h;
            d.h.biWidth = d.h.biHeight = 8;
            d.h.biPlanes = 1;
            d.h.biBitCount = (WORD)bpp;
            for (int i = 0; i < 256; i++)
                d.c[i] = (DWORD)i * 0x010203;
            if (u) {
                WORD *w = (WORD *)d.c;
                for (int i = 0; i < 256; i++)
                    w[i] = (WORD)(255 - i);
            }
            for (int i = 0; i < 1024; i++)
                d.bits[i] = (BYTE)(i * 5 + 1);
            struct { WORD v, n; PALETTEENTRY e[256]; } lp;
            lp.v = 0x300;
            lp.n = 256;
            for (int i = 0; i < 256; i++) {
                lp.e[i].peRed = (BYTE)(i * 2);
                lp.e[i].peGreen = (BYTE)(i * 7);
                lp.e[i].peBlue = (BYTE)(255 - i);
                lp.e[i].peFlags = 0;
            }
            HPALETTE p = CreatePalette((LOGPALETTE *)&lp);
            lp.e[250].peRed = 1;
            lp.e[5].peGreen = 77;
            for (int i = 0; i < 256; i++)
                lp.e[i].peBlue = (BYTE)(i * 3);
            HPALETTE p2 = CreatePalette((LOGPALETTE *)&lp);
            SetLastError(DEAD);
            HBRUSH b = CreateDIBPatternBrushPt(&d, (UINT)u);
            show_brush("brush", b, &d, NULL);
            if (b) {
                for (int k = 0; k < 3; k++) {       /* the default palette, one of ours, another */
                    begin();
                    HPALETTE op_ = SelectPalette(dc, k == 0 ? GetStockObject(DEFAULT_PALETTE) : k == 1 ? p : p2, FALSE);
                    SelectObject(dc, b);
                    PatBlt(dc, 0, 0, N, N, PATCOPY);
                    say(" %06lx %06lx %06lx %06lx", px[0] & 0xFFFFFF, px[1] & 0xFFFFFF, px[N] & 0xFFFFFF, px[N * 9 + 9] & 0xFFFFFF);
                    picture();
                    SelectPalette(dc, op_, FALSE);
                    SelectObject(dc, GetStockObject(WHITE_BRUSH));
                }
                DeleteObject(b);
            }
            DeleteObject(p);
            DeleteObject(p2);
            wsprintfA(n, "dibpattern-use%d-%dbpp", u, bpp);
            end(n);
        }
    for (int i = 0; i < 10; i++) {
        memset(&d, 0, sizeof d);
        d.h.biSize = sizeof d.h;
        d.h.biWidth = d.h.biHeight = 8;
        d.h.biPlanes = 1;
        d.h.biBitCount = 8;
        for (int k = 0; k < 256; k++)
            d.c[k] = (DWORD)k * 0x010203;
        for (int k = 0; k < 4096; k++)
            d.bits[k] = (BYTE)(k * 5 + 1);
        switch (i) {
        case 0: d.h.biCompression = BI_RLE8; break;
        case 1: d.h.biCompression = BI_RLE4; d.h.biBitCount = 4; break;
        case 2: d.h.biHeight = -8; break;
        case 3: d.h.biWidth = 16; d.h.biHeight = 16; break;
        case 4: d.h.biWidth = 4; d.h.biHeight = 4; break;
        case 5: d.h.biWidth = 7; break;
        case 6: d.h.biWidth = 0; break;
        case 7: d.h.biWidth = 32; d.h.biHeight = 10; break;
        case 8: d.h.biClrUsed = 16; break;
        case 9: d.h.biSize = 13; break;
        }
        SetLastError(DEAD);
        wsprintfA(n, "dibpattern-odd-%d", i);
        try_brush(n, CreateDIBPatternBrushPt(&d, DIB_RGB_COLORS), &d, NULL);
    }
    static const int sz[][2] = { { 8, 8 }, { 16, 16 }, { 4, 4 }, { 20, 20 }, { 7, 9 }, { 12, 8 }, { 8, 5 } };
    for (int i = 0; i < 7; i++)
        for (int k = 0; k < 2; k++) {           /* a monochrome bitmap, a 32-bit DIB section */
            HBITMAP bm;
            void *bits;
            if (k) {
                memset(&d, 0, sizeof d);
                d.h.biSize = sizeof d.h;
                d.h.biWidth = sz[i][0];
                d.h.biHeight = -sz[i][1];
                d.h.biPlanes = 1;
                d.h.biBitCount = 32;
                bm = CreateDIBSection(NULL, (BITMAPINFO *)&d, DIB_RGB_COLORS, &bits, NULL, 0);
                for (int j = 0; j < sz[i][0] * sz[i][1]; j++)
                    ((DWORD *)bits)[j] = (DWORD)j * 0x030507;
            } else {
                static BYTE m[80];
                for (int j = 0; j < 80; j++)
                    m[j] = (BYTE)(j * 37 + 11);
                bm = CreateBitmap(sz[i][0], sz[i][1], 1, 1, m);
            }
            wsprintfA(n, "pattern-%dx%d-%s", sz[i][0], sz[i][1], k ? "dib32" : "mono");
            HBRUSH b = CreatePatternBrush(bm);
            if (i & 1)
                DeleteObject(bm);
            try_brush(n, b, bm, NULL);
            if (!(i & 1))
                DeleteObject(bm);
        }
    for (int h = -2; h < 22; h++) {
        SetLastError(DEAD);
        wsprintfA(n, "hatch-%d", h);
        try_brush(n, CreateHatchBrush(h, RGB(12, 34, 56)), NULL, NULL);
    }
    static const POINT org[] = { { 1, 1 }, { 0x10000, -1 }, { 0x12345, 0x7FFFF }, { 40000, -40000 }, { 0, 0 } };
    for (int i = 0; i < 5; i++) {
        POINT was = { 77, 77 }, is = { 77, 77 };
        answer("Set", SetBrushOrgEx(dc, org[i].x, org[i].y, &was));
        GetBrushOrgEx(dc, &is);
        say(" was %d,%d is %d,%d", was.x, was.y, is.x, is.y);
    }
    POINT p = { 10, 20 };
    answer("Fix", FixBrushOrgEx(dc, 2, 3, &p));
    say(" %d,%d", p.x, p.y);
    GetBrushOrgEx(dc, &p);
    say(" is %d,%d", p.x, p.y);
    SetBrushOrgEx(dc, 0, 0, NULL);
    end("origin");
    LOGBRUSH l = { BS_NULL, 0, 0 };
    HBRUSH b = CreateBrushIndirect(&l);
    say(" stock=%d", b == GetStockObject(NULL_BRUSH));
    end("null");
}

/* solid brushes, pens, text colours on one-bit surfaces and a stretched
 * monochrome picture with a brush */
static void mono(void)
{
    static struct { BITMAPINFOHEADER h; DWORD c[2]; } bi;
    void *bits;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 16;
    bi.h.biHeight = -8;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 1;
    char n[60];
    for (int kind = 0; kind < 3; kind++) {      /* a black and white DIB, one of two other colours, a bitmap */
        HDC m = CreateCompatibleDC(NULL);
        bi.c[0] = kind ? 0x204060 : 0;
        bi.c[1] = kind ? 0xE0C080 : 0xFFFFFF;
        HBITMAP b = kind == 2 ? CreateBitmap(16, 8, 1, 1, NULL) : CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
        SelectObject(m, b);
        for (int c = 0; c < 40; c++) {
            COLORREF v = c < 17 ? RGB(c * 16 - (c == 16), c * 16 - (c == 16), c * 16 - (c == 16))
                : c < 24 ? RGB((c - 16) & 1 ? 255 : 0, (c - 16) & 2 ? 255 : 0, (c - 16) & 4 ? 255 : 0)
                : c < 31 ? RGB((c - 23) & 1 ? 128 : 0, (c - 23) & 2 ? 128 : 0, (c - 23) & 4 ? 128 : 0)
                : RGB(c * 53 & 255, c * 91 & 255, c * 29 & 255);
            PatBlt(m, 0, 0, 16, 8, WHITENESS);
            HBRUSH s = CreateSolidBrush(v);
            HGDIOBJ o = SelectObject(m, s);
            PatBlt(m, 0, 0, 16, 8, PATCOPY);
            say(" %06lx:", v);
            for (int y = 0; y < 8; y++) {
                int row = 0;
                for (int x = 0; x < 8; x++)
                    row = row * 2 + (GetPixel(m, x, y) == GetNearestColor(m, 0xFFFFFF));
                say("%02x", row);
            }
            say(",%06lx", GetNearestColor(m, v));
            SelectObject(m, o);
            DeleteObject(s);
        }
        wsprintfA(n, "solid-on-mono-%d", kind);
        end(n);
        DeleteDC(m);
        DeleteObject(b);
    }
    static const DWORD rops[] = { SRCCOPY, MERGECOPY, 0x00B8074A, 0x00CA07A9, SRCINVERT, PATPAINT, PATCOPY };
    for (int st = 0; st < 3; st++)              /* same size, larger, smaller */
        for (int r = 0; r < 7; r++)
            for (int brush = 0; brush < 3; brush++) {
                HDC m = CreateCompatibleDC(NULL);
                BYTE pat[32];
                for (int i = 0; i < 32; i++)
                    pat[i] = (BYTE)(i * 77 + 3);
                HBITMAP b = CreateBitmap(16, 16, 1, 1, pat);
                SelectObject(m, b);
                begin();
                SetTextColor(dc, RGB(200, 10, 20));
                SetBkColor(dc, RGB(30, 220, 40));
                HBRUSH s = brush == 0 ? CreateSolidBrush(RGB(90, 80, 250)) : brush == 1 ? CreateHatchBrush(HS_CROSS, RGB(90, 80, 250))
                    : CreatePatternBrush(b);
                SelectObject(dc, s);
                int w = st == 0 ? 16 : st == 1 ? 32 : 8;
                answer("ret", StretchBlt(dc, 1, 1, w, w, m, 0, 0, 16, 16, rops[r]));
                picture();
                SelectObject(dc, GetStockObject(WHITE_BRUSH));
                DeleteObject(s);
                DeleteDC(m);
                DeleteObject(b);
                wsprintfA(n, "stretch-%d-%06lx-%d", w, rops[r] >> 16, brush);
                end(n);
            }
}

/* pies and chords with a brush, and arcs */
static void pies(void)
{
    static const int a[][4] = { { 35, 10, 5, 12 }, { 5, 12, 35, 10 }, { 20, 0, 20, 40 }, { 0, 20, 40, 20 }, { 40, 40, 0, 0 }, { 35, 17, 35, 18 },
                                { 18, 0, 25, 1 }, { 39, 39, 39, 5 }, { 20, 20, 1, 1 } };
    static const int box[][4] = { { 4, 5, 34, 29 }, { 3, 3, 36, 36 }, { 8, 2, 21, 38 }, { 30, 30, 5, 9 } };
    char n[60];
    for (int k = 0; k < 2; k++)
        for (int b = 0; b < 4; b++)
            for (int i = 0; i < 9; i++)
                for (int p = 0; p < 3; p++) {
                    begin();
                    HPEN pen = p == 2 ? CreatePen(PS_SOLID, 4, 0) : GetStockObject(p ? NULL_PEN : BLACK_PEN);
                    SelectObject(dc, pen);
                    const int *q = box[b], *r = a[i];
                    if (k) Chord(dc, q[0], q[1], q[2], q[3], r[0], r[1], r[2], r[3]);
                    else Pie(dc, q[0], q[1], q[2], q[3], r[0], r[1], r[2], r[3]);
                    picture();
                    SelectObject(dc, GetStockObject(BLACK_PEN));
                    if (p == 2)
                        DeleteObject(pen);
                    wsprintfA(n, "%s-%d-%d-%s", k ? "chord" : "pie", b, i, p == 0 ? "pen" : p == 1 ? "fill" : "wide");
                    end(n);
                }
}

void __stdcall start(void)
{
    int port = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (*p == '/') {
            if (p[1] == 'A') all = 1;
            if (p[1] == 'C') check = 1;
            if (p[1] == 'T') port = 1;
        }
    if (!port) {                    /* WIN.INI's run= passes no switches */
        all = 1;
        log_file = CreateFileA("C:\\PATHPRB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = NULL;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = N;
    bi.bmiHeader.biHeight = -N;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(NULL);
    dib_ = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    HGDIOBJ old = SelectObject(dc, dib_);
    states();
    functions();
    uses();
    regions();
    clipping();
    brushes();
    mono();
    pies();
    SelectObject(dc, old);
    DeleteObject(dib_);
    DeleteDC(dc);
    if (check) {
        if (same + known + bad != sizeof refs / sizeof refs[0])
            bad++;                  /* cases are missing */
        wsprintfA(text, "PATHPRB: %d as Windows 98, %d known differences, %d changed", same, known, bad);
        note(text);
        note(bad ? "PATHPRB: FAIL" : "PATHPRB: PASS");
    }
    note("PATHPRB: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(bad != 0);
}
