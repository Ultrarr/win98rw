/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"

/* CreateHalftonePalette: 256 colours, the default palette's 20 static ones
 * at both ends, black and white among them */
void test_halftone(void)
{
    HPALETTE p = CreateHalftonePalette(NULL);
    PALETTEENTRY e[256], st[20];
    int ok = p && GetPaletteEntries(p, 0, 256, e) == 256 &&
             GetPaletteEntries(GetStockObject(DEFAULT_PALETTE), 0, 20, st) == 20;
#define SAMEPE(a, b) ((a).peRed == (b).peRed && (a).peGreen == (b).peGreen && (a).peBlue == (b).peBlue)
    for (int i = 0; ok && i < 10; i++)
        ok = SAMEPE(e[i], st[i]) && SAMEPE(e[246 + i], st[10 + i]);
    ok = ok && GetNearestPaletteIndex(p, RGB(0, 0, 0)) == 0 && e[255].peRed == 255 && e[255].peBlue == 255 &&
         e[GetNearestPaletteIndex(p, RGB(51, 102, 153))].peRed == 51 &&
         e[GetNearestPaletteIndex(p, RGB(51, 102, 153))].peBlue == 153;
    DeleteObject(p);
    if (!ok)
        fail(125, "CreateHalftonePalette");
}

/* The source position of a stretched pixel on Windows 98 SE
 * (docs/cleanroom/ati-base.md, "StretchBlt sampling at 16 bpp") */
int stretch_at(int i, int src, int dst, int across)
{
    int bias = src < dst ? src / 2 - across : src - dst / 2 - !across;
    if (src > dst && bias > src - 1)
        bias = src - 1;
    return src == dst ? i : (i * src + (bias > 0 ? bias : 0)) / dst;
}

/* Two DIB sections of a depth: the plain copy, and at 24 bits the pixels
 * that BLACKONWHITE joins; mirrored too. 11x9 to w x h. */
static void stretch_two(int bpp, int w, int h, int mode, int back)
{
    BITMAPINFO *bi = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *bi + 256 * 4);
    bi->bmiHeader = (BITMAPINFOHEADER){ sizeof(BITMAPINFOHEADER), 32, -32, 1, (WORD)bpp, BI_RGB, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 256; i++)
        bi->bmiColors[i].rgbRed = bi->bmiColors[i].rgbGreen = bi->bmiColors[i].rgbBlue = (BYTE)i;
    HDC dc[2];
    HGDIOBJ old[2];
    BYTE *bits[2];
    int by = bpp / 8, bad = 0;
    for (int i = 0; i < 2; i++) {
        dc[i] = CreateCompatibleDC(NULL);
        old[i] = SelectObject(dc[i], CreateDIBSection(NULL, bi, DIB_RGB_COLORS, (void **)&bits[i], NULL, 0));
        for (int k = 0; k < 32 * 32 * by; k++)
            bits[i][k] = i ? 0x5A : (BYTE)((k * 7213) >> 5);
        for (int k = 3; bpp == 32 && k < 32 * 32 * 4; k += 4)
            bits[i][k] = 0;
    }
    SetStretchBltMode(dc[1], mode);
    StretchBlt(dc[1], back ? 4 + w - 1 : 4, 3, back ? -w : w, h, dc[0], 6, 5, 11, 9, SRCCOPY);
    GdiFlush();
    int raster = back || (bpp == 24 && mode == BLACKONWHITE), joins = raster && mode == BLACKONWHITE;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = stretch_at(x, 11, w, 1), v = stretch_at(y, 9, h, 0);
            int u0 = joins && x ? stretch_at(x - 1, 11, w, 1) + 1 : joins ? 0 : u, v0 = joins && y ? stretch_at(y - 1, 9, h, 0) + 1 : joins ? 0 : v;
            if (!raster && !x && w < 11)
                u = u0 = stretch_at(0, 11, w, 0);
            for (int k = 0; k < (bpp == 32 ? 3 : by); k++) {
                int want = 255;
                for (int b = v0 < v ? v0 : v; b <= v; b++)
                    for (int a = u0 < u ? u0 : u; a <= u; a++)
                        want &= bits[0][((5 + b) * 32 + 6 + (back ? 10 - a : a)) * by + k];
                bad += bits[1][((3 + y) * 32 + 4 + x) * by + k] != want;
            }
        }
    if (bad) {
        char msg[80];
        wsprintfA(msg, "StretchBlt of %d bits to %dx%d mode %d%s: %d bytes", bpp, w, h, mode, back ? " mirrored" : "", bad);
        fail(288, msg);
    }
    for (int i = 0; i < 2; i++) {
        DeleteObject(SelectObject(dc[i], old[i]));
        DeleteDC(dc[i]);
    }
    HeapFree(GetProcessHeap(), 0, bi);
}

/* Compare every pixel against SE's rule, including clipped edges and
 * pixels skipped because the source lies outside the bitmap. */
void test_stretch_blt(void)
{
    static const struct blt_case { int dx, dy, dw, dh, sx, sy, sw, sh, flipx, flipy; } cases[] = {
        { 4, 4, 12, 12, 0, 0, 7, 5, 0, 0 },     /* overlapping, walk backwards */
        { 0, 0, 5, 4, 6, 7, 10, 9, 0, 0 },      /* shrink from a clipped origin */
        { 0, 0, 9, 7, 9, 8, 7, 8, 1, 0 },
        { 6, 7, 9, 9, 0, 0, 6, 5, 0, 1 },
        { 0, 0, 7, 5, 8, 6, 8, 10, 1, 1 },
        { 0, 0, 9, 7, -2, 8, 7, 5, 0, 0 },
        { 0, 0, 10, 7, 0, 9, 10, 5, 0, 0 },
        { 3, 3, 10, 10, 0, 0, 10, 10, 0, 0 },   /* unscaled overlapping rows */
        { 0, 0, 10, 5, -2, 11, 10, 5, 0, 1 },   /* flipped rows clipped on the left */
        { 0, 0, 10, 5, 9, -2, 10, 5, 0, 0 },    /* clipped on the right and top */
    };
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    DWORD *bits;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bm);
    if (!dc || !bm || !old || IntersectClipRect(dc, 1, 1, 15, 15) == ERROR)
        fail(158, "StretchBlt setup");
    SetStretchBltMode(dc, COLORONCOLOR);
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const struct blt_case *c = &cases[i];
        for (int p = 0; p < 256; p++)
            bits[p] = p;
        if (!StretchBlt(dc, c->dx, c->dy + (c->flipy ? c->dh - 1 : 0), c->dw, c->flipy ? -c->dh : c->dh,
                        dc, c->sx + (c->flipx ? c->sw - 1 : 0), c->sy, c->flipx ? -c->sw : c->sw, c->sh, SRCCOPY))
            fail(158, "StretchBlt");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16, u = x - c->dx, v = y - c->dy;
            DWORD want = p;
            if (x >= 1 && x < 15 && y >= 1 && y < 15 && u >= 0 && u < c->dw && v >= 0 && v < c->dh) {
                int col = stretch_at(u, c->sw, c->dw, 1);
                int sx = c->sx + (c->flipx ? c->sw - 1 - col : col);
                int sy = c->sy + stretch_at(c->flipy ? c->dh - 1 - v : v, c->sh, c->dh, 0);
                if (sx >= 0 && sx < 16 && sy >= 0 && sy < 16)
                    want = sy * 16 + sx;
            }
            if (bits[p] != want) {
                char msg[64];
                wsprintfA(msg, "StretchBlt case %u at %d,%d: %x, want %x", i, x, y, bits[p], want);
                fail(158, msg);
            }
        }
    }
    /* Only 14 pixels are visible, but the first offset times the source
     * width exceeds 32 bits. At x=1 the source position is exactly 1/2. */
    for (int x = 0; x < 16; x++)
        bits[x] = x;
    if (!StretchBlt(dc, -131072, 1, 131088, 1, dc, -65536, 0, 65544, 1, SRCCOPY))
        fail(158, "StretchBlt with large clipped offset");
    for (int x = 1; x < 15; x++)
        if (bits[16 + x] != (DWORD)(x / 2))
            fail(158, "StretchBlt clipped starting pixel or remainder");
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    static const BYTE depths[] = { 8, 24, 32 }, sizes[][2] = { { 22, 18 }, { 17, 20 }, { 5, 4 }, { 7, 21 }, { 23, 6 } };
    for (unsigned i = 0; i < sizeof depths; i++)
        for (unsigned k = 0; k < sizeof sizes / sizeof sizes[0]; k++)
            for (int back = 0; back < 2; back++) {
                stretch_two(depths[i], sizes[k][0], sizes[k][1], COLORONCOLOR, back);
                stretch_two(depths[i], sizes[k][0], sizes[k][1], BLACKONWHITE, back);
            }
}

/* GDI that was missing or faked until the stub sweep: mapping modes,
 * arcs, paths, polygon fill modes, flood fill, Bezier curves */
void test_gdi_curves(void)
{
    HDC sc = GetDC(NULL), m = CreateCompatibleDC(sc);
    HBITMAP bm = CreateCompatibleBitmap(sc, 100, 100);
    ReleaseDC(NULL, sc);
    HGDIOBJ ob = SelectObject(m, bm);
    const COLORREF W = RGB(255, 255, 255), K = 0, R = RGB(255, 0, 0);
#define CLEAR() PatBlt(m, 0, 0, 100, 100, WHITENESS)
    /* anisotropic: 10 logical units are 20 pixels */
    CLEAR();
    SetMapMode(m, MM_ANISOTROPIC);
    SetWindowExtEx(m, 10, 10, NULL);
    SetViewportExtEx(m, 20, 20, NULL);
    POINT pt = { 5, 5 };
    LPtoDP(m, &pt, 1);
    if (pt.x != 10 || pt.y != 10)
        fail(132, "LPtoDP with window 10x10 and viewport 20x20");
    PatBlt(m, 0, 0, 5, 5, BLACKNESS);
    /* Both products exceed 32 bits. Ties round away from zero. */
    SetWindowExtEx(m, 131072, -131072, NULL);
    SetViewportExtEx(m, -65536, -65536, NULL);
    pt.x = pt.y = 131073;
    if (!LPtoDP(m, &pt, 1) || pt.x != -65537 || pt.y != 65537)
        fail(132, "LPtoDP with large signed extents");
    SetMapMode(m, MM_TEXT);
    check_pixel(132, m, 9, 9, K, "PatBlt scaled by the mapping mode");
    check_pixel(132, m, 10, 10, W, "PatBlt scaled by the mapping mode");
    /* isotropic: the viewport shrinks to keep units square */
    SIZE ve;
    SetMapMode(m, MM_ISOTROPIC);
    SetWindowExtEx(m, 100, 100, NULL);
    SetViewportExtEx(m, 50, 200, NULL);
    GetViewportExtEx(m, &ve);
    if (ve.cx != 50 || ve.cy != 50)
        fail(132, "MM_ISOTROPIC keeps logical units square");
    /* metric: y grows upwards */
    SetMapMode(m, MM_LOMETRIC);
    pt.x = 0; pt.y = 10;
    DPtoLP(m, &pt, 1);
    if (pt.y >= 0)
        fail(132, "MM_LOMETRIC: y grows upwards");
    SetMapMode(m, MM_TEXT);
    /* a pie: the top right quarter, counterclockwise from 3 o'clock */
    CLEAR();
    HGDIOBJ obr = SelectObject(m, GetStockObject(BLACK_BRUSH));
    Pie(m, 10, 10, 90, 90, 90, 50, 50, 10);
    check_pixel(133, m, 70, 30, K, "Pie fills its sector");
    check_pixel(133, m, 30, 70, W, "Pie leaves the rest");
    /* a path of two rectangles, the inner one a hole when ALTERNATE */
    CLEAR();
    BeginPath(m);
    static const POINT outer[4] = { { 10, 10 }, { 40, 10 }, { 40, 40 }, { 10, 40 } };
    static const POINT inner[4] = { { 20, 20 }, { 30, 20 }, { 30, 30 }, { 20, 30 } };
    Polygon(m, outer, 4);
    Polygon(m, inner, 4);
    if (Rectangle(m, 50, 50, 60, 60))
        fail(134, "Rectangle has no place in a path, as on Windows 98");
    EndPath(m);
    SetPolyFillMode(m, ALTERNATE);
    if (!FillPath(m))
        fail(134, "BeginPath/EndPath/FillPath");
    check_pixel(134, m, 12, 12, K, "FillPath");
    check_pixel(134, m, 25, 25, W, "FillPath in ALTERNATE mode leaves the hole");
    BeginPath(m);
    MoveToEx(m, 1, 2, NULL);
    LineTo(m, 3, 4);
    EndPath(m);
    POINT pp[4];
    BYTE tt[4];
    if (GetPath(m, NULL, NULL, 0) != 2 || GetPath(m, pp, tt, 4) != 2 || tt[0] != PT_MOVETO || tt[1] != PT_LINETO ||
        pp[1].x != 3 || pp[1].y != 4)
        fail(134, "GetPath");
    AbortPath(m);
    /* WINDING fills both nested squares drawn the same way round */
    CLEAR();
    POINT sq[8] = { { 10, 10 }, { 40, 10 }, { 40, 40 }, { 10, 40 }, { 20, 20 }, { 30, 20 }, { 30, 30 }, { 20, 30 } };
    INT cnt[2] = { 4, 4 };
    SelectObject(m, GetStockObject(NULL_PEN));
    SetPolyFillMode(m, WINDING);
    PolyPolygon(m, sq, cnt, 2);
    check_pixel(135, m, 25, 25, K, "PolyPolygon in WINDING mode");
    SetPolyFillMode(m, ALTERNATE);
    CLEAR();
    PolyPolygon(m, sq, cnt, 2);
    check_pixel(135, m, 25, 25, W, "PolyPolygon in ALTERNATE mode");
    check_pixel(135, m, 15, 15, K, "PolyPolygon in ALTERNATE mode");
    SelectObject(m, GetStockObject(BLACK_PEN));
    /* flood fill inside a frame */
    CLEAR();
    SelectObject(m, GetStockObject(NULL_BRUSH));
    Rectangle(m, 10, 10, 50, 50);
    HBRUSH red = CreateSolidBrush(R);
    SelectObject(m, red);
    if (!FloodFill(m, 30, 30, K))
        fail(136, "FloodFill");
    check_pixel(136, m, 30, 30, R, "FloodFill inside the frame");
    check_pixel(136, m, 11, 11, R, "FloodFill to the frame");
    check_pixel(136, m, 10, 10, K, "FloodFill keeps the frame");
    check_pixel(136, m, 60, 60, W, "FloodFill stays inside");
    /* a straight Bezier */
    CLEAR();
    POINT bz[4] = { { 0, 50 }, { 33, 50 }, { 66, 50 }, { 99, 50 } };
    PolyBezier(m, bz, 4);
    check_pixel(137, m, 50, 50, K, "PolyBezier");
    SelectObject(m, obr);
    DeleteObject(red);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
#undef CLEAR
}

static int CALLBACK count_emr(HDC dc, HANDLETABLE *ht, const ENHMETARECORD *r, int nobj, LPARAM lp)
{
    (*(int *)lp)++;
    return PlayEnhMetaFileRecord(dc, ht, r, (UINT)nobj);
}

/* metafiles (recorded and played back), WidenPath, AngleArc and
 * SetTextJustification (AngleArc refuses, as on Windows 98) */
void test_gdi_metafiles(void)
{
    HDC sc = GetDC(NULL), m = CreateCompatibleDC(sc);
    HBITMAP bm = CreateCompatibleBitmap(sc, 100, 100);
    ReleaseDC(NULL, sc);
    HGDIOBJ ob = SelectObject(m, bm);
    const COLORREF W = RGB(255, 255, 255), K = 0, R = RGB(255, 0, 0);
#define CLEAR() PatBlt(m, 0, 0, 100, 100, WHITENESS)
    /* an enhanced metafile: a black square and a red line */
    HDC e = CreateEnhMetaFileA(NULL, NULL, NULL, "GUITEST\0square\0");
    if (!e || GetObjectType(e) != OBJ_ENHMETADC || GetDeviceCaps(e, TECHNOLOGY) != DT_RASDISPLAY)
        fail(138, "CreateEnhMetaFileA");
    /* SE faults on this call. Reject it without extending the bounds. */
    RECT invalid = { 0, 0, 5, 5 };
    int step = 3;
    if (ExtTextOutA(e, 0, 0, ETO_OPAQUE, &invalid, "x", (UINT)-1, &step) ||
        ExtTextOutW(e, 0, 0, ETO_OPAQUE, &invalid, L"x", (UINT)-1, &step) ||
        TextOutA(e, 0, 0, "x", -1) || TextOutW(e, 0, 0, L"x", -1))
        fail(138, "negative text length accepted");
    /* its visible area is the screen; the one of a new memory DC a pixel */
    RECT vis;
    if (GetClipBox(e, &vis) != SIMPLEREGION || vis.right != GetSystemMetrics(SM_CXSCREEN) || !PtVisible(e, 5, 5) ||
        IntersectClipRect(e, 0, 0, 95, 95) != SIMPLEREGION || GetClipBox(e, &vis) != SIMPLEREGION || vis.right != 95)
        fail(138, "the visible area of a metafile DC");
    HDC fresh = CreateCompatibleDC(NULL);
    if (GetClipBox(fresh, &vis) != SIMPLEREGION || vis.right != 1 || vis.bottom != 1)
        fail(138, "the visible area of a new memory DC");
    DeleteDC(fresh);
    HPEN rp = CreatePen(PS_SOLID, 1, R);
    SelectObject(e, GetStockObject(BLACK_BRUSH));
    Rectangle(e, 10, 10, 40, 40);
    SelectObject(e, rp);
    MoveToEx(e, 10, 60, NULL);
    LineTo(e, 90, 60);
    HDC src = CreateCompatibleDC(m);
    HBITMAP sb = CreateCompatibleBitmap(m, 10, 10);
    HGDIOBJ osb = SelectObject(src, sb);
    HBRUSH rb = CreateSolidBrush(R);
    RECT sr = { 0, 0, 10, 10 };
    FillRect(src, &sr, rb);
    BitBlt(e, 60, 10, 10, 10, src, 0, 0, SRCCOPY);
    SelectObject(src, osb);
    DeleteObject(sb);
    DeleteDC(src);
    DeleteObject(rb);
    SetBkMode(e, TRANSPARENT);
    TextOutA(e, 10, 70, "Hi", 2);
    HENHMETAFILE emf = CloseEnhMetaFile(e);
    ENHMETAHEADER eh;
    if (!emf || GetObjectType(emf) != OBJ_ENHMETAFILE || GetEnhMetaFileHeader(emf, sizeof eh, &eh) != sizeof eh ||
        eh.iType != EMR_HEADER || eh.dSignature != ENHMETA_SIGNATURE || eh.nRecords < 6 ||
        eh.rclBounds.left != 10 || eh.rclBounds.top != 10 || eh.rclBounds.right < 89 || eh.rclBounds.bottom < 75)
        fail(138, "CloseEnhMetaFile and its header");
    CLEAR();
    RECT to = { eh.rclBounds.left, eh.rclBounds.top, eh.rclBounds.right + 1, eh.rclBounds.bottom + 1 };
    if (!PlayEnhMetaFile(m, emf, &to))
        fail(138, "PlayEnhMetaFile");
    check_pixel(138, m, 25, 25, K, "PlayEnhMetaFile: the square");
    /* the frame is kept in .01 mm: a pixel either way is as Windows does */
    if (GetPixel(m, 50, 59) != R && GetPixel(m, 50, 60) != R && GetPixel(m, 50, 61) != R)
        fail(138, "PlayEnhMetaFile: the line");
    check_pixel(138, m, 65, 15, R, "PlayEnhMetaFile: the bitmap");
    check_pixel(138, m, 50, 30, W, "PlayEnhMetaFile: nothing else");
    int ink = 0;
    for (int y = 70; y < 90; y++)
        for (int x = 10; x < 30; x++)
            ink += GetPixel(m, x, y) == K;
    if (!ink)
        fail(138, "PlayEnhMetaFile: the text");
    /* its bits, a copy from them, the description, the records */
    UINT n = GetEnhMetaFileBits(emf, 0, NULL);
    BYTE *bits = HeapAlloc(GetProcessHeap(), 0, n);
    char desc[32];
    HENHMETAFILE copy = bits && GetEnhMetaFileBits(emf, n, bits) == n ? SetEnhMetaFileBits(n, bits) : NULL;
    if (!copy || n != eh.nBytes || GetEnhMetaFileDescriptionA(copy, sizeof desc, desc) != 16 || !same(desc, "GUITEST"))
        fail(139, "GetEnhMetaFileBits / SetEnhMetaFileBits / description");
    int recs = 0;
    CLEAR();
    if (!EnumEnhMetaFile(m, copy, count_emr, &recs, &to) || recs != (int)eh.nRecords)
        fail(139, "EnumEnhMetaFile visits every record");
    check_pixel(139, m, 25, 25, K, "EnumEnhMetaFile plays the records");
    DeleteEnhMetaFile(copy);
    HeapFree(GetProcessHeap(), 0, bits);
    /* a Windows metafile, played with the target's own mapping */
    HDC w = CreateMetaFileA(NULL);
    if (!w || GetDeviceCaps(w, TECHNOLOGY) != DT_METAFILE)
        fail(140, "the technology of a WMF recorder");
    SelectObject(w, GetStockObject(BLACK_BRUSH));
    Rectangle(w, 10, 10, 40, 40);
    HMETAFILE wmf = CloseMetaFile(w);
    if (!w || !wmf || GetObjectType(wmf) != OBJ_METAFILE || GetMetaFileBitsEx(wmf, 0, NULL) <= 18)
        fail(140, "CreateMetaFile / CloseMetaFile");
    CLEAR();
    if (!PlayMetaFile(m, wmf))
        fail(140, "PlayMetaFile");
    check_pixel(140, m, 25, 25, K, "PlayMetaFile: the square");
    check_pixel(140, m, 5, 5, W, "PlayMetaFile: nothing else");
    DeleteMetaFile(wmf);
    /* an EMF as a WMF and back */
    METAFILEPICT mp = { MM_ANISOTROPIC, eh.rclFrame.right - eh.rclFrame.left, eh.rclFrame.bottom - eh.rclFrame.top, NULL };
    UINT wn = GetWinMetaFileBits(emf, 0, NULL, MM_ANISOTROPIC, m);
    BYTE *wb = wn ? HeapAlloc(GetProcessHeap(), 0, wn) : NULL;
    HENHMETAFILE back = wb && GetWinMetaFileBits(emf, wn, wb, MM_ANISOTROPIC, m) == wn ? SetWinMetaFileBits(wn, wb, m, &mp) : NULL;
    CLEAR();
    if (!back || !PlayEnhMetaFile(m, back, &to))
        fail(141, "GetWinMetaFileBits / SetWinMetaFileBits");
    check_pixel(141, m, 25, 25, K, "an EMF through a WMF: the square");
    DeleteEnhMetaFile(back);
    HeapFree(GetProcessHeap(), 0, wb);
    DeleteEnhMetaFile(emf);
    SelectObject(m, GetStockObject(BLACK_PEN));
    DeleteObject(rp);
    /* WidenPath: a line 10 wide becomes an area */
    CLEAR();
    HPEN wide = CreatePen(PS_SOLID, 10, K);
    HGDIOBJ op = SelectObject(m, wide);
    HGDIOBJ obr = SelectObject(m, GetStockObject(BLACK_BRUSH));
    BeginPath(m);
    MoveToEx(m, 20, 50, NULL);
    LineTo(m, 80, 50);
    EndPath(m);
    if (!WidenPath(m) || !FillPath(m))
        fail(142, "WidenPath");
    check_pixel(142, m, 50, 53, K, "WidenPath: the area of the pen");
    check_pixel(142, m, 50, 60, W, "WidenPath: no wider than the pen");
    SelectObject(m, op);
    SelectObject(m, obr);
    DeleteObject(wide);
    /* AngleArc is one of the calls that Windows 98 has and refuses */
    POINT cp;
    MoveToEx(m, 50, 50, NULL);
    SetLastError(0);
    if (AngleArc(m, 50, 50, 20, 0.0f, 90.0f) || GetLastError() != ERROR_CALL_NOT_IMPLEMENTED ||
        !GetCurrentPositionEx(m, &cp) || cp.x != 50 || cp.y != 50)
        fail(143, "AngleArc");
    /* SetTextJustification widens the spaces */
    SIZE s0, s1;
    GetTextExtentPoint32A(m, "a b c", 5, &s0);
    SetTextJustification(m, 9, 2);
    GetTextExtentPoint32A(m, "a b c", 5, &s1);
    SetTextJustification(m, 0, 0);
    if (s1.cx != s0.cx + 9)
        fail(144, "SetTextJustification");
    /* scan line calls answer with the lines there were */
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } dbi = { 0 };
    dbi.h.biSize = sizeof dbi.h;
    dbi.h.biWidth = 8;
    dbi.h.biHeight = 8;
    dbi.h.biPlanes = 1;
    dbi.h.biBitCount = 32;
    static DWORD px[8 * 8];
    HBITMAP small = CreateCompatibleBitmap(m, 8, 4), whole = CreateCompatibleBitmap(m, 8, 8);
    if (SetDIBits(m, whole, 6, 10, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 2 ||
        GetDIBits(m, small, 0, 8, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 4 ||
        SetDIBitsToDevice(m, 0, 0, 8, 8, 0, 0, 0, 20, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 8)
        fail(148, "SetDIBits / GetDIBits / SetDIBitsToDevice answer with the scan lines done");
    DeleteObject(whole);
    /* as 16 colours: the VGA ones, and first the size for the bits (Acrobat
     * Reader 3 turns its toolbar pictures like this) */
    for (int i = 0; i < 64; i++)
        px[i] = 0xFF0000;
    dbi.h.biHeight = 4;
    SetDIBits(m, small, 0, 4, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS);
    dbi.h.biBitCount = 4;
    dbi.h.biSizeImage = 0;
    if (!GetDIBits(m, small, 0, 4, NULL, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) || dbi.h.biSizeImage != 16 ||
        GetDIBits(m, small, 0, 4, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 4 || px[0] != 0x99999999 ||
        dbi.c[9].rgbRed != 255 || dbi.c[9].rgbGreen || dbi.c[9].rgbBlue)
        fail(149, "GetDIBits of a screen bitmap as 16 colours");
    DeleteObject(small);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
#undef CLEAR
}
