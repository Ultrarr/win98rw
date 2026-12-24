/* SPDX-License-Identifier: GPL-2.0-or-later
 * Drawing while other threads take the CPU whenever they may (H08d): a
 * loop of drawing calls, pictures drawn in parts, DCs, bitmaps and windows
 * that go while they are drawn on. PAINTTEST.EXE (PAINTS_MAIN) is only
 * these, for Windows 98 too, where GUITEST does not load. */
#include "guitest.h"

#define W 200                           /* what is drawn on */
#define H 120
#define PW 260                          /* the picture */
#define PH 150

static volatile LONG spun, stop;
static DWORD photo[PW * PH];            /* 32 bits a pixel, bottom up */
static BYTE photo24[(PW * 3 + 3) / 4 * 4 * PH], photo8[(PW + 3) / 4 * 4 * PH];
static struct dib { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi32, bi24, bi8;

static DWORD WINAPI spinner(void *arg)
{
    (void)arg;
    while (!stop)
        if (!(++spun & 0xFFF))
            Sleep(0);
    return 0;
}
static DWORD WINAPI waker(void *arg)
{
    (void)arg;
    while (!stop)
        Sleep(1);
    return 0;
}

static void header(BITMAPINFOHEADER *h, int bpp)
{
    h->biSize = sizeof *h;
    h->biWidth = PW;
    h->biHeight = PH;
    h->biPlanes = 1;
    h->biBitCount = (WORD)bpp;
}

static void make_photo(void)
{
    header(&bi32.h, 32);
    header(&bi24.h, 24);
    header(&bi8.h, 8);
    for (int i = 0; i < 256; i++) {
        bi8.c[i].rgbRed = (BYTE)i;
        bi8.c[i].rgbGreen = (BYTE)(i * 7);
        bi8.c[i].rgbBlue = (BYTE)(255 - i);
    }
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            /* no white and no black in it */
            BYTE r = (BYTE)(20 + x % 200), g = (BYTE)(20 + y), b = (BYTE)(30 + (x * y) % 190);
            BYTE *p = photo24 + y * ((PW * 3 + 3) / 4 * 4) + x * 3;
            photo[y * PW + x] = (DWORD)r << 16 | (DWORD)g << 8 | b;
            p[0] = b, p[1] = g, p[2] = r;
            photo8[y * ((PW + 3) / 4 * 4) + x] = (BYTE)(x + y);
        }
}

static DWORD sum(DWORD s, const void *p, DWORD n)
{
    for (const BYTE *b = p; n--; b++)
        s = (s << 5 | s >> 27) ^ *b;
    return s;
}

/* a DIB section of W x H and its bits */
static HBITMAP section(HDC dc, int bpp, BYTE **bits)
{
    struct dib b = bi8;
    b.h.biWidth = W;
    b.h.biHeight = -H;
    b.h.biBitCount = (WORD)bpp;
    return CreateDIBSection(dc, (BITMAPINFO *)&b, DIB_RGB_COLORS, (void **)bits, NULL, 0);
}

/* every way a picture is drawn in parts, onto a surface of bpp bits, one
 * sum for each; clip: through a region of many rectangles */
#define CASES 13
static void draw_all(HDC screen, int bpp, HRGN clip, DWORD out[CASES])
{
    BYTE *bits, *from;
    HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
    HBITMAP bmp = section(screen, bpp, &bits), pic = section(screen, 24, &from);
    if (!dc || !src || !bmp || !pic)
        fail(247, "bitmaps to draw on");
    HGDIOBJ od = SelectObject(dc, bmp), os = SelectObject(src, pic);
    DWORD size = (DWORD)((W * bpp + 31) / 32 * 4 * H);
    StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY);
    for (int k = 0; k < CASES; k++) {
        int r;
        PatBlt(dc, 0, 0, W, H, WHITENESS);
        SelectClipRgn(dc, clip);
        SetStretchBltMode(dc, k == 3 ? BLACKONWHITE : COLORONCOLOR);
        switch (k) {
        case 0: r = StretchDIBits(dc, 0, 0, W, H, 0, 0, PW, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS, SRCCOPY); break;
        case 1: r = StretchDIBits(dc, W, H, -W, -H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY); break;
        case 2: r = StretchDIBits(dc, 5, -20, W * 2, H * 2, 9, 7, 90, 80, photo8, (BITMAPINFO *)&bi8, DIB_RGB_COLORS, SRCINVERT); break;
        case 3: r = StretchDIBits(dc, 3, 3, 70, 50, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY); break;
        case 4: r = SetDIBitsToDevice(dc, 2, 3, W, H, 10, 10, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS); break;
        case 5: r = SetDIBitsToDevice(dc, 0, 0, PW, PH, 0, 0, 40, 60, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS); break;
        case 6: r = StretchBlt(dc, 0, 0, W, H, src, 20, 20, 90, 70, SRCCOPY); break;
        case 7: r = StretchBlt(dc, W, 0, -W, H, src, 0, 0, W, H, SRCPAINT); break;
        case 8: r = BitBlt(dc, 4, 5, W, H, src, 0, 0, SRCCOPY); break;
        case 9: r = BitBlt(dc, 0, 0, W, H, src, 0, 0, 0x00B8074A); break;
        default: r = 1; break;
        }
        if (k >= 10) {
            HBITMAP b;
            BITMAPINFOHEADER h = bi24.h;
            SelectClipRgn(dc, NULL);
            if (k == 10) {              /* SetDIBits, and back with GetDIBits */
                b = CreateCompatibleBitmap(screen, PW, PH);
                r = SetDIBits(screen, b, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS) == PH;
            } else {
                b = CreateDIBitmap(screen, k == 11 ? &bi24.h : &bi8.h, CBM_INIT, k == 11 ? photo24 : photo8,
                                   k == 11 ? (BITMAPINFO *)&bi24 : (BITMAPINFO *)&bi8, DIB_RGB_COLORS);
            }
            void *m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof photo24);
            r = r && b && m && GetDIBits(screen, b, 0, PH, m, (BITMAPINFO *)&h, DIB_RGB_COLORS) == PH;
            out[k] = m ? sum(0, m, sizeof photo24) : 0;
            HeapFree(GetProcessHeap(), 0, m);
            DeleteObject(b);
        } else {
            GdiFlush();
            out[k] = sum(0, bits, size);
        }
        SelectClipRgn(dc, NULL);
        if (!r) {
            char b[100];
            wsprintfA(b, "drawing %d at %d bits a pixel", k, bpp);
            fail(247, b);
        }
    }
    SelectObject(dc, od);
    SelectObject(src, os);
    DeleteDC(dc);
    DeleteDC(src);
    DeleteObject(bmp);
    DeleteObject(pic);
}

/* A copy to more bits a pixel has the source's colours. The sums of the pictures
 * only compare two drawings of one build. */
static void test_colours(HDC screen)
{
    static const int from[] = { 4, 8, 24 }, to[] = { 24, 32 };
    for (int i = 0; i < 6; i++) {
        BYTE *bits, *pic;
        HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
        HBITMAP a = section(screen, to[i & 1], &bits), b = section(screen, from[i / 2], &pic);
        if (!dc || !src || !a || !b)
            fail(247, "bitmaps to copy colours");
        HGDIOBJ od = SelectObject(dc, a), os = SelectObject(src, b);
        PatBlt(dc, 0, 0, W, H, BLACKNESS);
        StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo8, (BITMAPINFO *)&bi8, DIB_RGB_COLORS, SRCCOPY);
        BitBlt(dc, 3, 2, W, H, src, 0, 0, SRCCOPY);
        GdiFlush();
        for (int y = 0; y < H - 2; y += 5)
            for (int x = 0; x < W - 3; x += 3) {
                COLORREF want = GetPixel(src, x, y), got = GetPixel(dc, x + 3, y + 2);
                if (got != want) {
                    char m[120];
                    wsprintfA(m, "a copy from %d to %d bits a pixel at %d,%d: %lx, not %lx", from[i / 2], to[i & 1], x, y, got, want);
                    fail(247, m);
                }
            }
        SelectObject(dc, od);
        SelectObject(src, os);
        DeleteDC(dc);
        DeleteDC(src);
        DeleteObject(a);
        DeleteObject(b);
    }
}

#ifndef PAINTS_MAIN                     /* SE takes other entries for some colours */
static int squared(int v) { return v * v; }

/* where SE takes a pixel from: a change by one at most is a plain copy */
static int scaled_at(int i, int src, int dst, int across, int plain)
{
    return !plain ? stretch_at(i, src, dst, across) : i < src ? i : src - 1;
}

/* Made larger and smaller, a pixel is the one of SE's rule. On an
 * 8-bit screen a colour of a DIB gets the nearest static colour. */
static void test_scaled(HDC screen)
{
    static const struct { short w, h, sw, sh; } sizes[] = {
        { 200, 120, 100, 60 }, { 200, 100, 67, 41 }, { 77, 51, 200, 120 }, { 199, 119, 200, 120 }, { 180, 120, 1, 3 } };
    char m[160];
    for (int i = 0; i < 3 * 5; i++) {
        static const int depths[] = { 8, 24, 32 };
        BYTE *bits, *pic;
        int bpp = depths[i / 5], w = sizes[i % 5].w, h = sizes[i % 5].h, sw = sizes[i % 5].sw, sh = sizes[i % 5].sh;
        HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
        HBITMAP a = section(screen, bpp, &bits), b = section(screen, 24, &pic);
        if (!dc || !src || !a || !b)
            fail(247, "bitmaps to scale");
        HGDIOBJ od = SelectObject(dc, a), os = SelectObject(src, b);
        SetDIBitsToDevice(src, 0, 0, W, H, 0, 0, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS);
        static COLORREF plain[H][W];
        if (bpp == 8) {                 /* an entry's colour may get another entry: ask a plain copy */
            BitBlt(dc, 0, 0, W, H, src, 0, 0, SRCCOPY);
            for (int y = 0; y < sh; y++)
                for (int x = 0; x < sw; x++)
                    plain[y][x] = GetPixel(dc, x, y);
        }
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, 0, 0, w, h, src, 0, 0, sw, sh, SRCCOPY);
        int edges = w - sw <= 1 && sw - w <= 1 && h - sh <= 1 && sh - h <= 1;
        for (int y = 0; y < h; y += 7)
            for (int x = 0; x < w; x += i & 1 ? 1 : 3) {
                /* the first column of a copy without conversion: by the rule of the rows */
                int u = scaled_at(x, sw, w, x || bpp != 24 || w > sw, edges), v = scaled_at(y, sh, h, 0, edges);
                COLORREF want = bpp == 8 ? plain[v][u] : GetPixel(src, u, v);
                COLORREF got = GetPixel(dc, x, y);
                if (got != want) {
                    wsprintfA(m, "%dx%d scaled to %dx%d at %d bits a pixel at %d,%d: %lx, not %lx", sw, sh, w, h, bpp, x, y, got, want);
                    fail(247, m);
                }
            }
        SelectObject(dc, od);
        SelectObject(src, os);
        DeleteDC(dc);
        DeleteDC(src);
        DeleteObject(a);
        DeleteObject(b);
    }
    if (GetDeviceCaps(screen, BITSPIXEL) != 8)
        return;
    static BYTE index[PW * PH];
    static DWORD rgb[PW * PH];
    PALETTEENTRY e[256];
    DWORD seed = 1;
    for (int i = 0; i < PW * PH; i++)   /* any colours */
        rgb[i] = (seed = seed * 1664525 + 1013904223) >> 8;
    GetSystemPaletteEntries(screen, 0, 256, e);
    HBITMAP b = CreateDIBitmap(screen, &bi32.h, CBM_INIT, rgb, (BITMAPINFO *)&bi32, DIB_RGB_COLORS);
    if (!b || !GetBitmapBits(b, sizeof index, index))
        fail(247, "a bitmap of all colours");
    for (int i = 0; i < PW * PH; i += 3) {
        DWORD c = rgb[(PH - 1 - i / PW) * PW + i % PW];
        int best = 1 << 30, got = 0;
        for (int k = 0; k < 256; k = k == 7 ? 248 : k + 1) {
            /* Windows 98 looks at the upper five bits (docs/cleanroom/colours.md) */
            int away = squared((e[k].peRed >> 3) - (int)(c >> 19 & 31)) + squared((e[k].peGreen >> 3) - (int)(c >> 11 & 31)) +
                       squared((e[k].peBlue >> 3) - (int)(c >> 3 & 31));
            if (away < best)
                best = away;
            if (k == index[i])
                got = away;
        }
        if (got != best || (index[i] > 7 && index[i] < 248)) {
            wsprintfA(m, "the colour %lx of a DIB became entry %d", c, index[i]);
            fail(247, m);
        }
    }
    DeleteObject(b);
}
#endif

/* A bitmap copied onto itself through a region of several rectangles: each
 * pixel is the one that was there before the copy, in every direction. */
static void test_self(HDC screen)
{
    static const int depths[] = { 8, 16, 24, 32 };
    for (int i = 0; i < 4 * 9 * 2; i++) {
        BYTE *bits, *was;
        int bpp = depths[i / 18], dx = (i / 2 % 3 - 1) * 7, dy = (i / 6 % 3 - 1) * 9;
        DWORD rop = i & 1 ? SRCINVERT : SRCCOPY;
        HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen), want = CreateCompatibleDC(screen);
        HBITMAP a = section(screen, bpp, &bits), b = section(screen, bpp, &was), c = section(screen, bpp, &was);
        HRGN rgn = CreateRectRgn(0, 0, W, H), hole = CreateRectRgn(60, 30, 110, 70), more = CreateRectRgn(90, 60, 150, 100);
        if (!dc || !src || !want || !a || !b || !c || !rgn || !hole || !more)
            fail(247, "bitmaps to copy onto themselves");
        HGDIOBJ o1 = SelectObject(dc, a), o2 = SelectObject(src, b), o3 = SelectObject(want, c);
        CombineRgn(rgn, rgn, hole, RGN_DIFF);
        CombineRgn(rgn, rgn, more, RGN_DIFF);
        StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo8, (BITMAPINFO *)&bi8, DIB_RGB_COLORS, SRCCOPY);
        BitBlt(dc, 0, 0, W, H, src, 0, 0, SRCCOPY);
        BitBlt(want, 0, 0, W, H, src, 0, 0, SRCCOPY);
        SelectClipRgn(dc, rgn);
        SelectClipRgn(want, rgn);
        BitBlt(dc, 10 + dx, 10 + dy, W - 20, H - 20, dc, 10, 10, rop);
        BitBlt(want, 10 + dx, 10 + dy, W - 20, H - 20, src, 10, 10, rop);
        for (int y = 0; y < H; y += 3)
            for (int x = i % 5; x < W; x += 5) {
                COLORREF w = GetPixel(want, x, y), got = GetPixel(dc, x, y);
                if (got != w) {
                    char m[120];
                    wsprintfA(m, "a copy onto itself by %d,%d at %d bits a pixel, %d,%d: %lx, not %lx", dx, dy, bpp, x, y, got, w);
                    fail(247, m);
                }
            }
        SelectObject(dc, o1);
        SelectObject(src, o2);
        SelectObject(want, o3);
        DeleteDC(dc);
        DeleteDC(src);
        DeleteDC(want);
        DeleteObject(a);
        DeleteObject(b);
        DeleteObject(c);
        DeleteObject(rgn);
        DeleteObject(hole);
        DeleteObject(more);
    }
}

/* Lines, polygons, fills and raster operations with random corners, one
 * sum for each kind. MORE=n draws n times as many of them. */
#ifndef MORE
#define MORE 1
#endif
#define SHAPES 22
#define CORNERS 60
static DWORD seed;
static int rnd(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16 & 0x7FFF) * (DWORD)n >> 15);
}
static COLORREF colour(void) { return RGB(rnd(256), rnd(256), rnd(256)); }
static void corners(POINT *p, int n, int off)
{
    for (int i = 0; i < n; i++) {
        p[i].x = rnd(W + 2 * off) - off;
        p[i].y = rnd(H + 2 * off) - off;
    }
}
/* the pen and brush are new ones; the old ones go */
static void tools(HDC dc, int style, int width, int kind, HBITMAP tile)
{
    HBRUSH b = kind == 0 ? CreateSolidBrush(colour()) : kind == 1 ? CreateHatchBrush(rnd(6), colour()) : CreatePatternBrush(tile);
    DeleteObject(SelectObject(dc, CreatePen(style, width, colour())));
    DeleteObject(SelectObject(dc, b));
    SetBkColor(dc, colour());
    SetTextColor(dc, colour());
    SetBrushOrgEx(dc, rnd(8), rnd(8), NULL);
}
static void draw_shapes(HDC screen, int bpp, HRGN clip, DWORD out[SHAPES])
{
    static const DWORD rops[] = { 0x00B8074A, NOTSRCCOPY, MERGEPAINT, SRCERASE, 0x00E20746, MERGECOPY, SRCPAINT, SRCINVERT };
    static const DWORD pats[] = { PATINVERT, DSTINVERT, 0x00A000C9, 0x000500A9, PATCOPY };
    static const int styles[] = { PS_SOLID, PS_DASH, PS_DOT, PS_DASHDOT, PS_DASHDOTDOT };
    BYTE *bits, *from, *bits8, *bits1, *tilebits;
    HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
    HBITMAP bmp = section(screen, bpp, &bits), pic = section(screen, 24, &from);
    HBITMAP pic8 = section(screen, 8, &bits8), pic1 = section(screen, 1, &bits1);
    struct dib t = bi24;
    t.h.biWidth = 5;
    t.h.biHeight = 7;
    HBITMAP tile = CreateDIBSection(screen, (BITMAPINFO *)&t, DIB_RGB_COLORS, (void **)&tilebits, NULL, 0);
    if (!dc || !src || !bmp || !pic || !pic8 || !pic1 || !tile)
        fail(247, "bitmaps to draw shapes on");
    HGDIOBJ od = SelectObject(dc, bmp), os = SelectObject(src, pic);
    DWORD size = (DWORD)((W * bpp + 31) / 32 * 4 * H);
    seed = 7;
    for (int i = 0; i < 16 * 7; i++)
        tilebits[i] = (BYTE)(i % 16 < 15 ? rnd(256) : 0);
    StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY);
    SelectObject(src, pic8);
    StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo8, (BITMAPINFO *)&bi8, DIB_RGB_COLORS, SRCCOPY);
    SelectObject(src, pic1);
    PatBlt(src, 0, 0, W, H, WHITENESS);
    Ellipse(src, 10, 10, 150, 100);
    Rectangle(src, 70, 30, 190, 60);
    for (int k = 0; k < SHAPES; k++) {
        POINT p[CORNERS];
        int r = 1;
        SelectObject(src, pic);
        SelectClipRgn(dc, NULL);
        SetROP2(dc, R2_COPYPEN);
        SetBkMode(dc, OPAQUE);
        BitBlt(dc, 0, 0, W, H, src, 0, 0, SRCCOPY);
        if (k == 9 || k == 10)
            PatBlt(dc, 0, 0, W, H, WHITENESS);
        SelectClipRgn(dc, clip);
        seed = (DWORD)k + 1;
#ifdef PAINTS_MAIN                      /* a flood fill there is a page fault in Windows 98 SE */
        if ((k == 9 || k == 10) && bpp == 32 && clip) {
            out[k] = 0;
            continue;
        }
#endif
        for (int more = 0; more < MORE; more++) {
            corners(p, CORNERS, 40);
            switch (k) {
            case 0: tools(dc, PS_SOLID, 1, 0, tile); r = Polyline(dc, p, CORNERS); break;
            case 1: tools(dc, styles[1 + more % 4], 1, 0, tile); r = Polyline(dc, p, CORNERS / 2); break;
            case 2:
                tools(dc, styles[1 + (more + 2) % 4], 1, 0, tile);
                SetBkMode(dc, TRANSPARENT);
                SetROP2(dc, 1 + rnd(16));
                r = Polyline(dc, p, CORNERS / 2);
                break;
            case 3: tools(dc, PS_SOLID, 2 + rnd(4), 0, tile); r = Polyline(dc, p, CORNERS / 2); break;
            case 4: tools(dc, PS_SOLID, 6 + rnd(9), 0, tile); SetROP2(dc, 1 + rnd(16)); r = Polyline(dc, p, CORNERS / 3); break;
            case 5: tools(dc, PS_SOLID, 1, 0, tile); r = Polygon(dc, p, CORNERS / 2); break;
            case 6:
                tools(dc, PS_DOT, 1, 1 + more % 2, tile);
                SetPolyFillMode(dc, WINDING);
                SetROP2(dc, 1 + rnd(16));
                r = Polygon(dc, p, CORNERS / 3);
                SetPolyFillMode(dc, ALTERNATE);
                break;
            case 7: {
                static const INT parts[] = { 3, 20, 7, 30 };
                static const DWORD lines[] = { 2, 20, 8, 30 };
                tools(dc, PS_SOLID, 3, 2, tile);
                SetROP2(dc, R2_XORPEN);
                r = PolyPolygon(dc, p, parts, 4) && PolyPolyline(dc, p, lines, 4) && PolylineTo(dc, p, 20);
                break;
            }
            case 8:
                tools(dc, styles[more % 5], 1, 0, tile);
                for (int i = 0; i + 1 < CORNERS; i += 2) {
                    SetROP2(dc, i & 4 ? R2_COPYPEN : R2_NOT);
                    MoveToEx(dc, p[i].x, p[i].y, NULL);
                    r &= 0 != LineTo(dc, p[i + 1].x, p[i + 1].y);
                }
                break;
            case 9: case 10: {
                /* areas between lines: up to the lines, then one colour */
                HPEN o = SelectObject(dc, GetStockObject(BLACK_PEN));
                Polyline(dc, p, 12);
                SelectObject(dc, o);
                tools(dc, PS_SOLID, 1, k == 9 ? 0 : more % 3, tile);
                for (int i = 0; i < 6; i++) {
                    int x = 2 + rnd(W - 4), y = 2 + rnd(H - 4);
                    ExtFloodFill(dc, x, y, i & 1 ? RGB(0, 0, 0) : GetPixel(dc, x, y), i & 1 ? FLOODFILLBORDER : FLOODFILLSURFACE);
                }
                break;
            }
            case 11:
                for (int i = 0; i < 10; i++) {
                    tools(dc, PS_SOLID, 1, i % 3, tile);
                    r &= 0 != PatBlt(dc, p[i].x, p[i].y, rnd(W) - 50, rnd(H) - 30, pats[i % 5]);
                }
                break;
            case 12:                    /* onto itself */
                for (int i = 0; i < 12; i++) {
                    tools(dc, PS_SOLID, 1, i % 3, tile);
                    r &= 0 != BitBlt(dc, rnd(30), i % 4 ? rnd(20) : 5, 150, 90, dc, rnd(30), i % 4 ? rnd(20) : 5, rops[i % 8]);
                }
                break;
            case 13: case 14:
                for (int i = 0; i < 9; i++) {
                    tools(dc, PS_SOLID, 1, i % 3, tile);
                    SelectObject(src, i % 3 == 0 ? pic : i % 3 == 1 ? pic8 : pic1);
                    r &= 0 != BitBlt(dc, rnd(90) - 20, rnd(60) - 20, 60 + rnd(100), 40 + rnd(60), src, rnd(30), rnd(20), rops[rnd(8)]);
                }
                break;
            case 15:
                for (int i = 0; i < 12; i++) {
                    tools(dc, i & 1 ? PS_NULL : PS_SOLID, 1, i % 3, tile);
                    SetROP2(dc, i & 4 ? 1 + rnd(16) : R2_COPYPEN);
                    if (i % 3 == 0)
                        r &= 0 != Rectangle(dc, p[i].x, p[i].y, p[i + 12].x, p[i + 12].y);
                    else if (i % 3 == 1)
                        r &= 0 != Ellipse(dc, p[i].x, p[i].y, p[i].x + 90, p[i].y + 70);
                    else
                        r &= 0 != RoundRect(dc, p[i].x, p[i].y, p[i].x + 90, p[i].y + 70, 20, 30);
                }
                break;
            case 16:                    /* curves */
                for (int i = 0; i < 4; i++) {
                    tools(dc, i & 1 ? PS_SOLID : styles[(more + i) % 5], i & 1 ? 1 + 2 * i : 1, 0, tile);
                    SetROP2(dc, i & 2 ? 1 + rnd(16) : R2_COPYPEN);
                    r &= 0 != (i == 3 ? PolyBezierTo(dc, p + 6, 12) : PolyBezier(dc, p + 5 * i, 25));
                }
                break;
            case 17:                    /* paths */
                for (int i = 0; i < 6; i++) {
                    tools(dc, i & 1 ? PS_SOLID : styles[(more + i) % 5], i & 1 ? 2 + 2 * i : 1, (i + 1) % 3, tile);
                    SetROP2(dc, i & 2 ? 1 + rnd(16) : R2_COPYPEN);
                    SetPolyFillMode(dc, i & 1 ? WINDING : ALTERNATE);
                    BeginPath(dc);
                    PolyBezier(dc, p + 4 * i, 13);
                    if (i & 1)
                        CloseFigure(dc);
                    Polygon(dc, p + 20 + 3 * i, 9);
                    r &= 0 != EndPath(dc);
                    r &= 0 != (i % 3 == 0 ? StrokePath(dc) : i % 3 == 1 ? FillPath(dc) : StrokeAndFillPath(dc));
                }
                SetPolyFillMode(dc, ALTERNATE);
                break;
            case 18:
                for (int i = 0; i < 9; i++) {
                    const POINT *a = &p[4 * i];
                    int x = a->x + 60 + rnd(150), y = a->y + 50 + rnd(90);
                    tools(dc, i & 1 ? PS_SOLID : styles[(more + i) % 5], i & 1 ? 2 + i : 1, (i + 1) % 3, tile);
                    SetROP2(dc, i & 4 ? 1 + rnd(16) : R2_COPYPEN);
                    if (i % 3 == 0)
                        Pie(dc, a->x, a->y, x, y, a[1].x, a[1].y, a[2].x, a[2].y);
                    else if (i % 3 == 1)
                        Chord(dc, a->x, a->y, x, y, a[1].x, a[1].y, a[2].x, a[2].y);
                    else
                        Arc(dc, a->x, a->y, x, y, a[1].x, a[1].y, a[2].x, a[2].y);
                }
                break;
            case 19:                    /* scaled onto itself, also over what it reads */
                for (int i = 0; i < 16; i++) {
                    int w = 30 + rnd(150), h = 20 + rnd(90), sw = i % 5 ? 30 + rnd(150) : w, sh = i % 5 ? 20 + rnd(90) : h;
                    int x = rnd(60) - 10, y = rnd(50) - 10, sx = rnd(60) - 5, sy = rnd(50) - 5;
                    tools(dc, PS_SOLID, 1, i % 3, tile);
                    SetStretchBltMode(dc, i % 7 == 6 ? BLACKONWHITE : COLORONCOLOR);
                    if (i % 4 == 2)
                        x += w, w = -w;
                    if (i % 4 == 3 || i == 6)
                        y += h, h = -h;
                    if (i == 8)
                        sx = x, sy = y;
                    StretchBlt(dc, x, y, w, h, dc, sx, sy, sw, sh, i % 3 ? SRCCOPY : rops[rnd(8)]);
                }
                break;
            case 20: {                  /* regions */
                HRGN g = CreatePolygonRgn(p, CORNERS / 2, more & 1 ? WINDING : ALTERNATE);
                for (int i = 0; i < 5; i++) {
                    HBRUSH b = i == 1 ? CreateHatchBrush(rnd(6), colour()) : CreatePatternBrush(tile);
                    tools(dc, PS_SOLID, 1, i % 3, tile);
                    SetBkMode(dc, i & 1 ? TRANSPARENT : OPAQUE);
                    OffsetRgn(g, rnd(9) - 4, rnd(9) - 4);
                    r &= 0 != (i < 2 ? FillRgn(dc, g, b) : i == 2 ? InvertRgn(dc, g) : i == 3 ? PaintRgn(dc, g) : FrameRgn(dc, g, b, 2, 3));
                    DeleteObject(b);
                }
                SetBkMode(dc, OPAQUE);
                DeleteObject(g);
                break;
            }
            case 21:                    /* large ones */
                for (int i = 0; i < 12; i++) {
                    tools(dc, i & 1 ? PS_SOLID : styles[(more + i) % 5], i & 1 ? 1 + 2 * i : 1, i / 2 % 3, tile);
                    SetROP2(dc, i & 2 ? 1 + rnd(16) : R2_COPYPEN);
                    SetBkMode(dc, i % 5 ? OPAQUE : TRANSPARENT);
                    int x = rnd(60) - 20, y = rnd(40) - 20, x1 = W - rnd(50) + 10, y1 = H - rnd(40) + 10;
                    r &= 0 != (i % 3 == 0 ? Rectangle(dc, x, y, x1, y1) : i % 3 == 1 ? Ellipse(dc, x, y, x1, y1) :
                                            RoundRect(dc, x, y, x1, y1, 50, 70));
                }
                break;
            }
            if (k < 8 && more % 3 == 0) {   /* corners far outside */
                corners(p, 6, 9000);
                r = r && (k < 5 ? Polyline(dc, p, 6) : Polygon(dc, p, 6));
            }
            if (!r) {
                char b[100];
                wsprintfA(b, "shape %d at %d bits a pixel", k, bpp);
                fail(247, b);
            }
        }
        GdiFlush();
        out[k] = sum(0, bits, size);
    }
    SelectClipRgn(dc, NULL);
    SetROP2(dc, R2_COPYPEN);
    DeleteObject(SelectObject(dc, GetStockObject(BLACK_PEN)));
    DeleteObject(SelectObject(dc, GetStockObject(WHITE_BRUSH)));
    SelectObject(dc, od);
    SelectObject(src, os);
    DeleteDC(dc);
    DeleteDC(src);
    DeleteObject(bmp);
    DeleteObject(pic);
    DeleteObject(pic8);
    DeleteObject(pic1);
    DeleteObject(tile);
}

/* ------------------------------ what goes while a thread draws on it */

static HANDLE go, done, built;              /* built: a path is ready, its one drawing call comes */
static HDC volatile job_dc, job_src;
static HBITMAP volatile job_bmp;
static volatile LONG job;
static DWORD WINAPI painter(void *arg)
{
    (void)arg;
    for (;;) {
        WaitForSingleObject(go, INFINITE);
        switch (job) {
        case 0:
            return 0;
        case 1:
            StretchDIBits(job_dc, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY);
            break;
        case 2:
            StretchBlt(job_dc, 0, 0, W, H, job_src, 0, 0, W / 2, H / 2, SRCCOPY);
            break;
        case 3:
            SetDIBits(job_dc, job_bmp, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS);
            break;
        case 4: {
            static BYTE back[sizeof photo24];
            BITMAPINFOHEADER h = bi24.h;
            GetDIBits(job_dc, job_bmp, 0, PH, back, (BITMAPINFO *)&h, DIB_RGB_COLORS);
            break;
        }
        case 5: {                       /* rectangles around it all, one in another: many edges a row */
            static POINT p[400];
            for (int i = 0; i < 400; i++) {
                int off = 10 + i / 4;
                p[i].x = (i + 1) & 2 ? PW + off : -off;
                p[i].y = i & 2 ? PH + off : -off;
            }
            SetPolyFillMode(job_dc, WINDING);
            Polygon(job_dc, p, 400);
            break;
        }
        case 6:
            ExtFloodFill(job_dc, 9, 9, RGB(255, 255, 255), FLOODFILLSURFACE);
            break;
        case 7: case 8: {               /* a path all over it, by the brush, by a pen of 400 pixels */
            HPEN wide = job == 8 ? CreatePen(PS_SOLID, 400, RGB(128, 128, 128)) : NULL;
            HGDIOBJ o = wide ? SelectObject(job_dc, wide) : NULL;
            BeginPath(job_dc);
            for (int i = 0; i < 60; i++)
                Rectangle(job_dc, 0, 0, 1, 1), MoveToEx(job_dc, -20 - i, -20, NULL), LineTo(job_dc, PW + 20, -20),
                    LineTo(job_dc, PW + 20 + i, PH + 20), LineTo(job_dc, -20, PH + 20 + i), CloseFigure(job_dc);
            EndPath(job_dc);
            SetPolyFillMode(job_dc, WINDING);
            SetEvent(built);
            if (wide)
                StrokePath(job_dc);
            else
                FillPath(job_dc);
            if (o)
                SelectObject(job_dc, o);
            DeleteObject(wide);
            break;
        }
        case 9: case 10: {              /* a region of all of it in many pieces */
            HRGN g = CreateRectRgn(0, 0, 0, 0), t = CreateRectRgn(0, 0, 0, 0);
            for (int i = 0; i < 2 * PH; i++) {
                SetRectRgn(t, i & 1 ? PW / 2 : 0, i / 2, i & 1 ? PW : PW / 2, i / 2 + 1);
                CombineRgn(g, g, t, RGN_OR);
            }
            DeleteObject(t);
            if (job == 9) {
                FillRgn(job_dc, g, GetStockObject(GRAY_BRUSH));
            } else {
                Pie(job_dc, -400, -400, PW + 400, PH + 400, PW + 400, PH / 2, PW + 400, PH / 2);
                Ellipse(job_dc, -400, -400, PW + 400, PH + 400);
            }
            DeleteObject(g);
            break;
        }
        case 11:                        /* onto itself: nothing but white, or another one's colour */
            StretchBlt(job_dc, PW - 1, 0, -PW, PH, job_dc, 0, 0, PW, PH, SRCCOPY);
            break;
        }
        SetEvent(done);
    }
}

static void paint_wait(void)
{
    if (WaitForSingleObject(done, 20000))
        fail(248, "a drawing call does not come back");
}

static HBITMAP blank(HDC screen, HDC dc, HGDIOBJ *old)
{
    HBITMAP b = CreateCompatibleBitmap(screen, PW, PH);
    HGDIOBJ o = SelectObject(dc, b);
    if (old)
        *old = o;
    PatBlt(dc, 0, 0, PW, PH, WHITENESS);
    SelectObject(dc, GetStockObject(GRAY_BRUSH));
    return b;
}

/* the pixels of a W x H area that are not white */
static int coloured(HDC dc)
{
    int n = 0;
    for (int y = 0; y < H; y += 3)
        for (int x = 0; x < W; x += 3)
            n += GetPixel(dc, x, y) != RGB(255, 255, 255);
    return n;
}

static void test_deleted(HDC screen)
{
    int inside = 0, again = 0;
    char b[200];
    for (int round = 0; round < 132; round++) {
        HGDIOBJ old, old2;
        HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
        HBITMAP bmp = blank(screen, dc, &old), from = blank(screen, src, &old2);
        int how = round < 48 ? round & 3 : round & 1;   /* the last ones: a polygon, a flood fill */
        if (how == 3) {                 /* a bitmap that no DC holds */
            SelectObject(dc, old);
            job_dc = screen;
        } else {
            job_dc = dc;
        }
        job_src = src;
        job_bmp = bmp;
        job = how == 0 ? 1 : how == 1 ? 1 : how == 2 ? 2 : round & 4 ? 3 : 4;
        if (round >= 48)
            job = round & 2 ? 5 : 6;
        if (round >= 72)                /* paths, a region, shapes, a copy onto itself */
            job = 7 + (round - 72) / 2 % 5;
        ResetEvent(done);
        SetEvent(go);
        if (job == 7 || job == 8)       /* on another DC the calls that build a path would draw */
            WaitForSingleObject(built, 20000);
        Sleep(1 + round / 4 % 3);
        inside += WaitForSingleObject(done, 0) == WAIT_TIMEOUT;
        HDC dc2 = NULL;
        HBITMAP other;
        HGDIOBJ old3 = NULL;
        int all = (H + 2) / 3 * ((W + 2) / 3), n;
        if (how == 0) {                 /* another bitmap is selected */
            dc2 = dc;
            other = CreateCompatibleBitmap(screen, PW, PH);
            HDC t = CreateCompatibleDC(screen);
            HGDIOBJ o = SelectObject(t, other);
            PatBlt(t, 0, 0, PW, PH, WHITENESS);
            SelectObject(t, o);
            DeleteDC(t);
            SelectObject(dc, other);
        } else {                        /* it goes, and others take its place */
            DeleteDC(how == 2 ? src : dc);
            DeleteObject(how == 2 ? from : bmp);
            dc2 = CreateCompatibleDC(screen);
            again += dc2 == (how == 2 ? src : dc);
            other = blank(screen, dc2, &old3);
        }
        paint_wait();
        /* a call that came first drew on the old one; one that came late
         * found the new one in its place and drew all of it */
        n = coloured(dc2);
        if (n && n != all) {
            wsprintfA(b, "a drawing call went on on another object (round %d, %d of %d)", round, n, all);
            fail(248, b);
        }
        if (how == 0) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteObject(other);
            DeleteDC(dc);
        } else {
            SelectObject(dc2, old3);
            DeleteObject(other);
            DeleteDC(dc2);
            if (how == 2) {
                SelectObject(dc, old);
                DeleteDC(dc);
                DeleteObject(bmp);
            }
        }
        if (how != 2) {
            SelectObject(src, old2);
            DeleteDC(src);
            DeleteObject(from);
        }
    }
    wsprintfA(b, "paints: an object went inside a call %d times of 132, its handle came back %d times", inside, again);
    note(b);
}

/* a window is moved, sized and closed while a thread draws in it, below
 * another one that must stay as it is */
static void test_windows(HDC screen)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    HWND top = CreateWindowExA(WS_EX_TOPMOST, "GuiTestPaint", NULL, WS_POPUP | WS_VISIBLE, 60, 60, W, H, NULL, NULL, inst, NULL);
    HDC tdc = GetDC(top);
    int inside = 0;
    char b[200];
    if (!top || !tdc)
        fail(249, "the window on top");
    PatBlt(tdc, 0, 0, W, H, WHITENESS);
    for (int round = 0; round < 36; round++) {
        HWND w = CreateWindowExA(0, "GuiTestPaint", NULL, WS_POPUP | WS_VISIBLE, 20 + round, 30, W, H, NULL, NULL, inst, NULL);
        UpdateWindow(w);
        HDC dc = GetDC(w);
        job_dc = dc;
        job = round < 24 ? 1 : 5;
        SelectObject(dc, GetStockObject(GRAY_BRUSH));
        ResetEvent(done);
        SetEvent(go);
        Sleep(1);
        inside += WaitForSingleObject(done, 0) == WAIT_TIMEOUT;
        MoveWindow(w, 100, 90 - round, W + round, H, TRUE);
        Sleep(1);
        SetWindowPos(w, NULL, 0, 0, W / 2, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (round & 1)                  /* else it closes when the call is over */
            Sleep(1);
        else
            paint_wait();
        ReleaseDC(w, dc);
        DestroyWindow(w);
        if (round & 1)
            paint_wait();
        pump();
        GdiFlush();
        int n = coloured(tdc);
        if (n) {
            wsprintfA(b, "a window below another drew over it (round %d, %d)", round, n);
            fail(249, b);
        }
    }
    ReleaseDC(top, tdc);
    DestroyWindow(top);
    (void)screen;
    wsprintfA(b, "paints: a window moved inside a call %d times of 36", inside);
    note(b);
}

void test_paints(void)
{
    char b[300];
    WNDCLASSA wc = { 0, DefWindowProcA, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "GuiTestPaint" };
    if (!RegisterClassA(&wc))
        fail(246, "register the class of the paints");
    make_photo();
    HDC screen = GetDC(NULL);
    HRGN clip = CreateRectRgn(0, 0, 0, 0);
    for (int i = 0; i < 30; i++) {      /* rectangles that begin and end on different rows */
        HRGN r = CreateRectRgn(i * 7, i * 5 % 40, i * 7 + 4, H - i * 3 % 50);
        CombineRgn(clip, clip, r, RGN_OR);
        DeleteObject(r);
    }
    test_colours(screen);
    test_self(screen);
#ifndef PAINTS_MAIN
    test_scaled(screen);
#endif
    static const int depths[] = { 8, 16, 24, 32, 1, 4 };
    static DWORD want[8][CASES], got[CASES], shapes[12][SHAPES], shape[SHAPES];
    DWORD id;
    for (int i = 0; i < 8; i++)
        draw_all(screen, depths[i / 2], i & 1 ? clip : NULL, want[i]);
    wsprintfA(b, "paints: the pictures' sum %lx", sum(0, want, sizeof want));   /* to compare two builds */
    note(b);
    for (int i = 0; i < 12; i++) {
        draw_shapes(screen, depths[i / 2], i & 1 ? clip : NULL, shapes[i]);
        wsprintfA(b, "paints: the shapes' sum %lx at %d bits a pixel%s", sum(0, shapes[i], sizeof shapes[i]), depths[i / 2],
                  i & 1 ? ", clipped" : "");
        note(b);
#ifdef PAINTS_MAIN
        for (int k = 0; k < SHAPES; k++) {
            wsprintfA(b, "shape %d: %lx", k, shapes[i][k]);
            note(b);
        }
#endif
    }

    HANDLE spin = CreateThread(NULL, 0, spinner, NULL, 0, &id), wake = CreateThread(NULL, 0, waker, NULL, 0, &id);
    SetThreadPriority(wake, THREAD_PRIORITY_TIME_CRITICAL);

    /* a program that only draws: the computing thread gets its quanta */
    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ old;
    HBITMAP bmp = blank(screen, mem, &old);
    DWORD t = GetTickCount();
    LONG last = spun;
    int turns = 0;
    while (GetTickCount() - t < 1000) {
        Rectangle(mem, 0, 0, PW, PH);
        turns += spun != last;
        last = spun;
    }
    if (turns < 3) {
        wsprintfA(b, "a thread that only draws let others run %d times in a second", turns);
        fail(246, b);
    }
    wsprintfA(b, "paints: others ran %d times in a second", turns);
    note(b);

    /* the same pixels with others in between */
    for (int i = 0; i < 8; i++) {
        draw_all(screen, depths[i / 2], i & 1 ? clip : NULL, got);
        for (int k = 0; k < CASES; k++)
            if (got[k] != want[i][k]) {
                wsprintfA(b, "drawing %d at %d bits a pixel%s: %lx, alone %lx", k, depths[i / 2], i & 1 ? ", clipped" : "",
                          got[k], want[i][k]);
                fail(247, b);
            }
    }
    for (int i = 0; i < 12; i++) {
        draw_shapes(screen, depths[i / 2], i & 1 ? clip : NULL, shape);
        for (int k = 0; k < SHAPES; k++)
            if (shape[k] != shapes[i][k]) {
                wsprintfA(b, "shape %d at %d bits a pixel%s: %lx, alone %lx", k, depths[i / 2], i & 1 ? ", clipped" : "",
                          shape[k], shapes[i][k]);
                fail(247, b);
            }
    }
    wsprintfA(b, "paints: %d pictures as alone", 8 * CASES + 12 * SHAPES);
    note(b);

    go = CreateEventA(NULL, FALSE, FALSE, NULL);
    built = CreateEventA(NULL, FALSE, FALSE, NULL);
    done = CreateEventA(NULL, TRUE, FALSE, NULL);
    HANDLE th = CreateThread(NULL, 0, painter, NULL, 0, &id);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HPEN first = CreatePen(PS_SOLID, 1, 1);
    DeleteObject(first);
    test_deleted(screen);
    test_windows(screen);
    HPEN p = CreatePen(PS_SOLID, 1, 1);
    DeleteObject(p);
#ifndef PAINTS_MAIN                     /* our handles: the lowest free one comes first */
    if (p != first) {
        wsprintfA(b, "GDI objects are left (%lx, before %lx)", (DWORD)p, (DWORD)first);
        fail(248, b);
    }
#endif
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    job = 0;
    SetEvent(go);
    stop = 1;
    if (WaitForSingleObject(th, 5000) || WaitForSingleObject(spin, 5000) || WaitForSingleObject(wake, 5000))
        fail(249, "the busy threads' end");
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(bmp);
    DeleteObject(clip);
    ReleaseDC(NULL, screen);
    CloseHandle(th);
    CloseHandle(spin);
    CloseHandle(wake);
    CloseHandle(go);
    CloseHandle(done);
    CloseHandle(built);
    UnregisterClassA("GuiTestPaint", wc.hInstance);
}

#ifdef PAINTS_MAIN
static void say(const char *a, const char *b)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
    if (b)
        say(b, NULL);
}
void note(const char *what) { say("PAINTTEST ", what); say("\r\n", NULL); }
void fail(int n, const char *what)
{
    say("PAINTTEST FAIL: ", what);
    say("\r\n", NULL);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static DWORD dice;
static int roll(int n)                  /* 0 to n - 1 */
{
    dice = dice * 1664525 + 1013904223;
    return (int)((dice >> 12) % (DWORD)n);
}

/* StretchBlt and StretchDIBits between all kinds of bitmaps: any size and
 * direction, partly outside, all modes, with and without a clip region. One
 * sum of the pixels for each pair, to compare two builds. */
static void scales(void)
{
    static const int kinds[] = { 0, 8, 555, 565, 24, 32, 1, 4 };    /* 0: like the screen */
    static const DWORD rops[] = { SRCCOPY, SRCCOPY, SRCCOPY, SRCCOPY, SRCAND, SRCPAINT, SRCINVERT, NOTSRCCOPY, 0x00B8074A };
    static struct { BITMAPINFOHEADER h; DWORD c[256]; } bi[8];
    static BYTE back[W * 4 * H];
    HDC screen = GetDC(NULL), dc[8], src[8];
    BYTE *bits[8], *from[8];
    HRGN clip = CreateEllipticRgn(5, 5, W - 20, H - 7);
    HBRUSH hatch = CreateHatchBrush(HS_DIAGCROSS, RGB(200, 30, 90));
    dice = 1;
    for (int k = 0; k < 8; k++) {
        int bpp = kinds[k] ? kinds[k] > 500 ? 16 : kinds[k] : 8;
        header(&bi[k].h, bpp);
        for (int i = 0; i < 256; i++)
            bi[k].c[i] = bpp == 1 ? i ? 0xE0C020 : 0x204060 : (DWORD)(i * 0x0F3D07 & 0xFFFFFF);
        if (kinds[k] == 565) {
            bi[k].h.biCompression = BI_BITFIELDS;
            bi[k].c[0] = 0xF800, bi[k].c[1] = 0x7E0, bi[k].c[2] = 0x1F;
        }
        src[k] = CreateCompatibleDC(screen);
        SelectObject(src[k], CreateDIBSection(screen, (BITMAPINFO *)&bi[k], DIB_RGB_COLORS, (void **)&from[k], NULL, 0));
        int pitch = (PW * bpp + 31) / 32 * 4;
        for (int i = 0; i < pitch * PH; i++)    /* noise, and below it runs of one colour */
            from[k][i] = (BYTE)(i < pitch * PH / 2 ? roll(256) : i / 48 * 37);
        bi[k].h.biWidth = W;
        bi[k].h.biHeight = -H;
        dc[k] = CreateCompatibleDC(screen);
        bits[k] = NULL;
        SelectObject(dc[k], kinds[k] ? CreateDIBSection(screen, (BITMAPINFO *)&bi[k], DIB_RGB_COLORS, (void **)&bits[k], NULL, 0) :
                                       CreateCompatibleBitmap(screen, W, H));
        SelectObject(dc[k], hatch);
        bi[k].h.biWidth = PW;
        bi[k].h.biHeight = PH;
    }
    for (int d = 0; d < 6; d++)
        for (int s = 0; s < 8; s++)
            for (int dib = 0; dib < 2; dib++) {
                DWORD total = 0;
                char line[100];
                for (int i = 0; i < 40 * MORE; i++) {
                    int w = 1 + roll(i & 1 ? 500 : 120), h = 1 + roll(i & 1 ? 300 : 90), x = roll(W) - 40, y = roll(H) - 30;
                    int sw = 1 + roll(i & 2 ? 260 : 60), sh = 1 + roll(i & 2 ? 150 : 40), sx = roll(PW) - 20, sy = roll(PH) - 20;
                    DWORD rop = rops[roll(9)];
                    if (i % 8 == 7)
                        w = sw * 2, h = sh * 2;
                    if (i % 16 == 9)
                        w = 700000 + roll(9999), x = -roll(600000);
                    if (!roll(5))
                        x += w, w = -w;
                    if (!roll(5))
                        y += h, h = -h;
                    if (i & 4) {        /* all of the source is there */
                        sw = sw > PW ? PW : sw;
                        sx = roll(PW - sw + 1);
                        sy = roll(PH - sh + 1);
                    }
                    SelectClipRgn(dc[d], roll(3) ? NULL : clip);
                    SetStretchBltMode(dc[d], 1 + roll(3));
                    if (dib)
                        StretchDIBits(dc[d], x, y, w, h, sx, sy, sw, sh, from[s], (BITMAPINFO *)&bi[s], DIB_RGB_COLORS, rop);
                    else
                        StretchBlt(dc[d], x, y, w, h, src[s], sx, sy, sw, sh, rop);
                    if (!bits[d])
                        GetBitmapBits(GetCurrentObject(dc[d], OBJ_BITMAP), sizeof back, back);
                    int bpp = d ? bi[d].h.biBitCount : GetDeviceCaps(screen, BITSPIXEL);
                    total = sum(total, bits[d] ? bits[d] : back, (DWORD)((W * bpp + 31) / 32 * 4 * H));
                }
                wsprintfA(line, "%s from %d bits to %d: %08lx", dib ? "StretchDIBits" : "StretchBlt", kinds[s], kinds[d], total);
                note(line);
            }
    for (int s = 0; s < 8; s++) {
        BITMAPINFOHEADER o = bi24.h;
        o.biSize = sizeof o, o.biPlanes = 1, o.biBitCount = 24, o.biWidth = PW, o.biHeight = PH;
        for (int more = 0; more < 3; more++) {      /* a larger one, the same, a smaller one than the bits */
            char line[100];
            BITMAPINFOHEADER as = bi[s].h;
            as.biWidth += 9 - 9 * more;
            as.biHeight += 5 - 5 * more;
            HBITMAP b = CreateDIBitmap(screen, &as, CBM_INIT, from[s], (BITMAPINFO *)&bi[s], DIB_RGB_COLORS);
            for (DWORD i = 0; i < sizeof photo24; i++)
                ((volatile BYTE *)photo24)[i] = 0;
            GetDIBits(screen, b, 0, PH, photo24, (BITMAPINFO *)&o, DIB_RGB_COLORS);
            wsprintfA(line, "CreateDIBitmap from %d bits: %08lx", kinds[s], sum(0, photo24, sizeof photo24));
            note(line);
            DeleteObject(b);
        }
    }
}

void WINAPI start(void)
{
    test_paints();
    scales();
    note("done");
    ExitProcess(0);
}
#endif
