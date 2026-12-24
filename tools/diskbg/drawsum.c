/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Checksums of random drawing, to compare two builds of GDI32: curves,
 * polygons, arcs, lines, paths and regions on DIB sections of every depth,
 * with clip regions, raster operations, wide and styled pens and
 * coordinates far outside. Run through scripts/wndgap.sh with
 * PROBE=DRAWSUM on both builds: every line has to be the same. */
#include <windows.h>
#include "opphase.h"

#define W 300
#define H 200
#define BLOCKS 100                      /* a line each, of CALLS calls */
#define CALLS 60

static DWORD seed;
static int rnd(int n)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 12) % (DWORD)n);
}
/* mostly on the surface, some around it, few far away */
static int at(int size)
{
    int k = rnd(40);
    return k < 28 ? rnd(size) : k < 38 ? rnd(3 * size) - size : k < 39 ? rnd(4000) - 2000 : rnd(200000) - 100000;
}
static DWORD sum;
static void add(DWORD v) { sum = (sum << 5 | sum >> 27) + v * 2654435761u; }

static POINT pt[64];
static void points(int n)
{
    int close = rnd(3), x = at(W), y = at(H);
    for (int i = 0; i < n; i++) {
        pt[i].x = close ? x + rnd(80) - 40 : at(W);
        pt[i].y = close ? y + rnd(80) - 40 : at(H);
        if (!rnd(6) && i)
            pt[i].y = pt[i - 1].y;
        if (!rnd(6) && i)
            pt[i].x = pt[i - 1].x;
    }
}

static HRGN region(void)
{
    int l = at(W), t = at(H), w = rnd(160), h = rnd(160), n;
    switch (rnd(6)) {
    case 0: return CreateRectRgn(l, t, l + w, t + h);
    case 1: return CreateEllipticRgn(l, t, l + w, t + h);
    case 2: return CreateRoundRectRgn(l, t, l + w, t + h, rnd(60), rnd(60));
    case 3: {
        INT c[2] = { 3 + rnd(6), 3 + rnd(6) };
        points(c[0] + c[1]);
        return CreatePolyPolygonRgn(pt, c, 2, 1 + rnd(2));
    }
    default:
        n = 3 + rnd(12);
        points(n);
        return CreatePolygonRgn(pt, n, 1 + rnd(2));
    }
}

static void add_region(HRGN r)
{
    static BYTE buf[65536];
    DWORD n = r ? GetRegionData(r, sizeof buf, (RGNDATA *)buf) : 0;
    add(n);
    for (DWORD i = 0; i < n / 4; i++)
        add(((DWORD *)buf)[i]);
}

static HRGN kept;
static void one(HDC dc)
{
    int l = at(W), t = at(H), w = rnd(200) - 5, h = rnd(200) - 5, n;
    HGDIOBJ pen, brush;
    static const BYTE rops[6] = { R2_XORPEN, R2_NOT, R2_MASKPEN, R2_MERGEPEN, R2_NOP, R2_NOTCOPYPEN };
    COLORREF ink = RGB(rnd(256), rnd(256), rnd(256));
    pen = !rnd(12) ? GetStockObject(NULL_PEN) :
          CreatePen(rnd(6) ? PS_SOLID : rnd(7), rnd(4) ? 1 : rnd(9), ink);
    brush = !rnd(6) ? GetStockObject(NULL_BRUSH) : !rnd(6) ? CreateHatchBrush(rnd(6), ink) :
            CreateSolidBrush(rnd(2) ? RGB(rnd(256), rnd(256), rnd(256)) : RGB(255, 0, 0));
    pen = SelectObject(dc, pen);
    brush = SelectObject(dc, brush);
    SetROP2(dc, rnd(4) ? R2_COPYPEN : rops[rnd(6)]);
    SetPolyFillMode(dc, 1 + rnd(2));
    SetBkMode(dc, 1 + rnd(2));
    if (!rnd(8)) {
        if (rnd(3)) {
            HRGN c = region();
            add((DWORD)ExtSelectClipRgn(dc, c, rnd(2) ? RGN_COPY : RGN_DIFF));
            DeleteObject(c);
        } else {
            SelectClipRgn(dc, NULL);
        }
    }
    switch (rnd(14)) {
    case 0: case 1: case 2:
        n = 1 + 3 * (1 + rnd(4));
        points(n);
        add((DWORD)PolyBezier(dc, pt, (DWORD)n));
        break;
    case 3:
        n = 2 + rnd(30);
        points(n);
        add((DWORD)Polyline(dc, pt, n));
        break;
    case 4:
        n = 2 + rnd(14);
        points(n);
        add((DWORD)Polygon(dc, pt, n));
        break;
    case 5: {
        INT c[3] = { 2 + rnd(6), 2 + rnd(6), 2 + rnd(6) };
        points(c[0] + c[1] + c[2]);
        add((DWORD)PolyPolygon(dc, pt, c, 3));
        break;
    }
    case 6: add((DWORD)Pie(dc, l, t, l + w, t + h, at(W), at(H), at(W), at(H))); break;
    case 7: add((DWORD)Chord(dc, l, t, l + w, t + h, at(W), at(H), at(W), at(H))); break;
    case 8: add((DWORD)Arc(dc, l, t, l + w, t + h, at(W), at(H), at(W), at(H))); break;
    case 9: add((DWORD)(rnd(2) ? Ellipse(dc, l, t, l + w, t + h) : RoundRect(dc, l, t, l + w, t + h, rnd(90), rnd(90)))); break;
    case 10:
        MoveToEx(dc, l, t, NULL);
        add((DWORD)LineTo(dc, at(W), at(H)));
        add((DWORD)Rectangle(dc, l, t, l + w, t + h));
        break;
    case 11: {
        n = 1 + 3 * (1 + rnd(3));
        BeginPath(dc);
        points(n);
        PolyBezier(dc, pt, (DWORD)n);
        if (rnd(2)) {
            points(6);
            Polygon(dc, pt, 6);
        }
        points(3);
        PolyBezierTo(dc, pt, 3);
        if (rnd(2))
            CloseFigure(dc);
        EndPath(dc);
        switch (rnd(5)) {
        case 0: add((DWORD)StrokePath(dc)); break;
        case 1: add((DWORD)FillPath(dc)); break;
        case 2: add((DWORD)StrokeAndFillPath(dc)); break;
        case 3: {
            HRGN r = PathToRegion(dc);
            add_region(r);
            DeleteObject(r);
            break;
        }
        default: {
            static POINT p[2048];
            static BYTE k[2048];
            add((DWORD)FlattenPath(dc));
            n = GetPath(dc, p, k, 2048);
            add((DWORD)n);
            for (int i = 0; i < n; i++)
                add((DWORD)p[i].x * 31 + (DWORD)p[i].y * 17 + k[i]);
            AbortPath(dc);
        }
        }
        break;
    }
    default: {
        HRGN r = region();
        if (rnd(2)) {
            add((DWORD)CombineRgn(kept, kept, r, 1 + rnd(4)));
            if (!rnd(12))
                SetRectRgn(kept, 0, 0, rnd(W), rnd(H));
            else if (!rnd(6))
                add((DWORD)OffsetRgn(kept, rnd(21) - 10, rnd(21) - 10));
            add_region(kept);
            add((DWORD)FillRgn(dc, kept, (HBRUSH)GetCurrentObject(dc, OBJ_BRUSH)));
        } else {
            add_region(r);
            add((DWORD)PaintRgn(dc, r));
        }
        DeleteObject(r);
    }
    }
    DeleteObject(SelectObject(dc, pen));
    DeleteObject(SelectObject(dc, brush));
}

void WINAPI start(void)
{
    static const BYTE depth[6] = { 32, 8, 16, 1, 24, 4 };
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    char line[80];
    phase(0);
    kept = CreateRectRgn(0, 0, 50, 50);
    for (int k = 0; k < 6; k++) {
        void *bits;
        ZeroMemory(&bi, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = W;
        bi.h.biHeight = rnd(2) ? H : -H;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = depth[k];
        for (int i = 0; i < 256; i++) {
            bi.c[i].rgbRed = (BYTE)(depth[k] == 1 ? -i : i * 37);
            bi.c[i].rgbGreen = (BYTE)(depth[k] == 1 ? -i : i * 91);
            bi.c[i].rgbBlue = (BYTE)(depth[k] == 1 ? -i : i * 151);
        }
        HDC dc = CreateCompatibleDC(NULL);
        HGDIOBJ b = SelectObject(dc, CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0));
        for (int i = 0; i < BLOCKS; i++) {
            seed = (DWORD)(k * 1000 + i + 1) * 7919u;
            sum = 0;
            SelectClipRgn(dc, NULL);
            SetRectRgn(kept, 20, 20, 120, 120);
            PatBlt(dc, 0, 0, W, H, WHITENESS);
            for (int j = 0; j < CALLS; j++) {
                one(dc);
                if (j % 10 == 9)        /* before others cover it */
                    for (int m = 0; m < (W * depth[k] + 31) / 32 * H; m++)
                        add(((DWORD *)bits)[m]);
            }
            wsprintfA(line, "DRAWSUM %d.%d %08lx\r\n", depth[k], i, sum);
            debug_out(line);
        }
        DeleteObject(SelectObject(dc, b));
        DeleteDC(dc);
    }
    debug_out("DRAWSUM done\r\n");
    ExitProcess(0);
}
