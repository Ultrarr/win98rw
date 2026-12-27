/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"

/* Hash the whole table in order, including repeated colours. The values
 * come from Win98 SE on both Rage Pro display drivers. */
DWORD palette_hash(const PALETTEENTRY *p, UINT n)
{
    DWORD hash = 0;
    for (UINT i = 0; i < n; i++)
        hash = hash * 31 ^ RGB(p[i].peRed, p[i].peGreen, p[i].peBlue);
    return hash;
}

void test_system_palette(HDC dc, int indexed)
{
    HPALETTE stock = GetStockObject(DEFAULT_PALETTE);
    PALETTEENTRY e[256];
    if (GetSystemPaletteEntries(NULL, 0, 1, e) ||
        GetSystemPaletteEntries(dc, 15, 3, NULL) != 20 ||
        GetSystemPaletteEntries(dc, 0, 256, e) != 256 ||
        palette_hash(e, 256) != (indexed ? 0xB87F1D87 : 0xB764606B))
        fail(159, "system palette colours or count");
    for (int i = 0; i < 256; i++)
        if (e[i].peFlags != (!indexed && i >= 10 && i < 246 ? PC_NOCOLLAPSE : 0))
            fail(159, "system palette flags");
    e[2].peRed = 42;
    if (GetSystemPaletteEntries(dc, 254, 4, e) != 2 || e[1].peRed != 255 || e[2].peRed != 42 ||
        GetSystemPaletteEntries(dc, 256, 1, e) != 0 ||
        GetSystemPaletteEntries(dc, 33, 4, e) != 4 ||
        RGB(e[1].peRed, e[1].peGreen, e[1].peBlue) != (indexed ? RGB(191, 159, 63) : RGB(51, 51, 0)))
        fail(160, "partial system palette");
    HPALETTE p = CreateHalftonePalette(dc);
    if (!p || (indexed ? p == stock : p != stock) ||
        GetPaletteEntries(p, 0, 256, e) != (indexed ? 256u : 20u) ||
        palette_hash(e, indexed ? 256 : 20) != (indexed ? 0xB764606B : 0x3C0E671B))
        fail(161, "halftone palette for device context");
    if (p != stock)
        DeleteObject(p);
    p = CreateHalftonePalette(NULL);
    if (!p || p == stock || GetPaletteEntries(p, 0, 256, e) != 256 ||
        palette_hash(e, 256) != 0xB764606B)
        fail(162, "halftone palette without a device context");
    for (int i = 0; i < 256; i++)
        if (e[i].peFlags != (i >= 10 && i < 246 ? PC_NOCOLLAPSE : 0))
            fail(162, "halftone palette flags");
    DeleteObject(p);
}

/* select b with a new origin: it stays the one of the first selection
 * until the brush is taken out, on Windows 98 also until it is unrealized */
static BOOL select_at(HDC dc, HBRUSH b, int x, int y)
{
    return SelectObject(dc, GetStockObject(WHITE_BRUSH)) && UnrealizeObject(b) &&
           SetBrushOrgEx(dc, x, y, NULL) && SelectObject(dc, b);
}

/* Win98 SE DIB words for a solid RGB(133,134,135) brush. Inspect
 * the storage directly so these tests do not depend on GetPixel. */
static void test_brush16(HDC dc, WORD *bits, int rgb565, BITMAPINFO *bi)
{
    static const WORD tile[2][16] = {
        { 0x4210, 0x3DF0, 0x4210, 0x3DEF, 0x4210, 0x4210, 0x3E10, 0x4210,
          0x4210, 0x3DEF, 0x4210, 0x3DF0, 0x3E10, 0x4210, 0x4210, 0x4210 },
        { 0x8430, 0x7C10, 0x8430, 0x7C0F, 0x8410, 0x8430, 0x7C10, 0x8430,
          0x8430, 0x7C0F, 0x8430, 0x7C10, 0x7C10, 0x8430, 0x8410, 0x8430 }
    };
    const WORD *want = tile[rgb565];
    RECT r = { 0, 0, 4, 4 };
    HBRUSH b = CreateSolidBrush(RGB(133, 134, 135));
    if (!b || !FillRect(dc, &r, b))
        fail(164, "16-bit FillRect");
    for (int i = 0; i < 16; i++)
        if (bits[i] != want[i])
            fail(164, "16-bit brush tile");
    HGDIOBJ old = SelectObject(dc, b);
    if (!old || !select_at(dc, b, 1, 3) || !SetBrushOrgEx(dc, 2, 2, NULL) || !PatBlt(dc, 1, 0, 3, 4, PATINVERT))
        fail(165, "offset brush");
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int i = y * 4 + x;
            WORD mask = x ? want[((y + 1) & 3) * 4 + x - 1] : 0;
            if (bits[i] != (want[i] ^ mask))
                fail(165, "brush origin or PATINVERT");
        }
    select_at(dc, b, 0, 0);
    /* Clip the middle of each shape to this 4 by 4 DIB. The outlines
     * lie outside it, so this only tests the brush and the ROP. */
    POINT box[4] = { { -6, -6 }, { 10, -6 }, { 10, 10 }, { -6, 10 } };
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
    int rop = SetROP2(dc, R2_XORPEN);
    for (int shape = 0; shape < 4; shape++) {
        for (int i = 0; i < 16; i++)
            bits[i] = 0x52A5;
        BOOL ok;
        if (shape == 0) ok = Rectangle(dc, -6, -6, 10, 10);
        else if (shape == 1) ok = Ellipse(dc, -6, -6, 10, 10);
        else if (shape == 2) ok = Polygon(dc, box, 4);
        else ok = RoundRect(dc, -6, -6, 10, 10, 6, 6);
        for (int i = 0; i < 16; i++)
            if (!ok || bits[i] != (want[i] ^ 0x52A5))
                fail(167, "16-bit shape interior with XOR brush");
    }
    SetROP2(dc, rop);
    SelectObject(dc, pen);

    HDC src = CreateCompatibleDC(dc);
    WORD *s;
    HBITMAP bmp = CreateDIBSection(dc, bi, DIB_RGB_COLORS, (void **)&s, NULL, 0);
    HGDIOBJ prev = SelectObject(src, bmp);
    if (!src || !bmp || !prev)
        fail(168, "16-bit source bitmap");
    for (int i = 0; i < 16; i++)
        s[i] = i & 1 ? 0xD6AD : 0xFFFF;
    if (!select_at(dc, b, 1, 3) || !BitBlt(dc, 0, 0, 4, 4, src, 0, 0, MERGECOPY))
        fail(168, "MERGECOPY");
    for (int i = 0; i < 16; i++) {
        int j = ((i + 4) & 12) + ((i + 3) & 3);
        if (bits[i] != (want[j] & s[i]))
            fail(168, "MERGECOPY brush phase or mask");
    }
    select_at(dc, b, 0, 0);
    if (!StretchBlt(dc, 0, 0, 4, 4, src, 0, 0, 2, 2, SRCCOPY))
        fail(169, "16-bit stretch");
    for (int i = 0; i < 16; i++) {
        if (bits[i] != s[(i >> 1) & 1])
            fail(169, "SRCCOPY must preserve bit 15");
        bits[i] = 0;
    }
    if (!StretchBlt(dc, 0, 0, 4, 4, src, 0, 0, 2, 2, PATPAINT))
        fail(169, "PATPAINT");
    for (int i = 0; i < 16; i++) {
        WORD v = s[(i >> 1) & 1] & (rgb565 ? 0xFFFF : 0x7FFF);
        if (bits[i] != (WORD)(want[i] | ~v))
            fail(169, "PATPAINT brush or source bit 15");
    }
    SelectObject(src, prev);
    DeleteObject(bmp);
    DeleteDC(src);
    SelectObject(dc, old);
    DeleteObject(b);
    b = CreateSolidBrush(RGB(5, 1, 4));
    if (!b || !FillRect(dc, &r, b))
        fail(166, "dark brush");
    DeleteObject(b);
    for (int i = 0; i < 16; i++)
        if (bits[i])
            fail(166, "black brush should be uniform");
}

/* Check DIB words directly, including the side pixels where the brush
 * and a one-pixel pen overlap. Windows 98 SE, RGB565. */
void test_rounded_shapes(HDC screen)
{
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = { 0 };
    bi.h.biSize = sizeof bi.h;
    bi.h.biPlanes = 1;
    bi.h.biWidth = 24;
    bi.h.biHeight = -16;
    bi.h.biBitCount = 16;
    bi.h.biCompression = BI_BITFIELDS;
    bi.masks[0] = 0xF800; bi.masks[1] = 0x7E0; bi.masks[2] = 31;
    WORD *p;
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&p, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bm);
    if (!dc || !bm || !old)
        fail(170, "rounded shape bitmap");
    HGDIOBJ brush = SelectObject(dc, GetStockObject(WHITE_BRUSH));
    HGDIOBJ pen = SelectObject(dc, GetStockObject(BLACK_PEN));
    static const char rows[][24] = {
        ".......#########.......",
        "....###ooooooooo###....",
        "...#ooooooooooooooo#...",
        "..#ooooooooooooooooo#..",
        ".#ooooooooooooooooooo#.",
        "#ooooooooooooooooooooo#",
        "#ooooooooooooooooooooo#",
    };
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!Ellipse(dc, 0, 0, 23, 13))
        fail(170, "wide ellipse");
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 24; x++) {
            char c = y < 13 && x < 23 ? rows[y <= 6 ? y : 12 - y][x] : '.';
            if (p[y * 24 + x] != (c == '#' ? 0 : c == 'o' ? 0xFFFF : 0x52A5))
                fail(170, "ellipse pen and brush spans");
        }
    SelectObject(dc, GetStockObject(NULL_PEN));
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!Ellipse(dc, 0, 0, 14, 14) || p[3] != 0x52A5 || p[4] != 0xFFFF ||
        p[8] != 0xFFFF || p[9] != 0x52A5 || p[12 * 24 + 3] != 0xFFFF || p[13 * 24 + 6] != 0x52A5)
        fail(171, "even ellipse with null pen");

    SelectObject(dc, GetStockObject(BLACK_PEN));
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!RoundRect(dc, 0, 0, 16, 16, 8, 8) || p[2] != 0x52A5 || p[3] != 0 ||
        p[24 + 2] != 0 || p[24 + 3] != 0xFFFF || p[15 * 24 + 12] != 0 || p[15 * 24 + 13] != 0x52A5)
        fail(172, "rounded rectangle corners");
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    IntersectClipRect(dc, 3, 0, 16, 16);
    SetROP2(dc, R2_XORPEN);
    if (!RoundRect(dc, 0, 0, 16, 16, 8, 8) || p[3] != 0xAD5A || p[12] != 0x52A5 ||
        p[24 + 2] != 0x52A5 || p[24 + 3] != 0xAD5A || p[15 * 24 + 6] != 0x52A5)
        fail(173, "clipped XOR brush under the outline");
    SelectObject(dc, pen);
    SelectObject(dc, brush);
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
}

/* A bitmap of 8 bits stretched onto itself, as on Windows 98 SE: sampled
 * like one of 16 bits, from the pixels as they were, a mirrored one too. A
 * pixel is its column and row, 16 * y + x. */
void test_stretch8(HDC screen)
{
    static const BYTE wide[] = { 0, 0, 1, 2, 2, 3, 4, 4, 5, 6, 6, 7 }, tall[] = { 0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    BYTE *d;
    HDC dc = CreateCompatibleDC(screen);
    for (int i = 0; i < 256; i++)
        bi.c[i] = (RGBQUAD){ (BYTE)i, (BYTE)(i * 7), (BYTE)(i / 2), 0 };    /* 0 and 1 to 255 differ in blue */
    HBITMAP bm = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&d, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bm);
    if (!dc || !bm || !old)
        fail(286, "8-bit stretch setup");
    for (int k = 0; k < 5; k++) {
        for (int p = 0; p < 256; p++) d[p] = (BYTE)p;
        SetStretchBltMode(dc, k == 2 ? BLACKONWHITE : k == 3 ? WHITEONBLACK : COLORONCOLOR);
        DWORD rop = k == 1 ? SRCINVERT : SRCCOPY;
        if (!(k == 4 ? StretchBlt(dc, 15, 0, -16, 16, dc, 0, 0, 16, 16, rop) :
              k >= 2 ? StretchBlt(dc, 3, 2, 6, 6, dc, 0, 0, 12, 12, rop) : StretchBlt(dc, 1, 2, 12, 12, dc, 0, 0, 8, 8, rop)))
            fail(286, "8-bit stretch");
        for (int p = 0; p < 256; p++) {
            int x = p % 16 - (k == 4 ? 0 : k >= 2 ? 3 : 1), y = p / 16 - (k == 4 ? 0 : 2), size = k == 4 ? 16 : k >= 2 ? 6 : 12, want = p;
            if (x >= 0 && x < size && y >= 0 && y < size)
                want = k == 4 ? 16 * y + 15 - x : k == 3 ? 16 * (2 * y + 1) + 2 * x + 1 : k == 2 ? 32 * y + 2 * x :
                       (16 * tall[y] + wide[x]) ^ (k ? p : 0);
            if (d[p] != want) {
                char msg[96];
                wsprintfA(msg, "8-bit stretch %d at %d,%d got %x want %x", k, p % 16, p / 16, d[p], want);
                fail(286, msg);
            }
        }
    }
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
}

/* Fills, inversions and blits through a region of many narrow rectangles
 * give the pixels that they give rectangle by rectangle. A large DIB
 * section begins black, also where another one was. */
void test_comb(HDC screen)
{
    enum { CW = 100, CH = 50, TEETH = 30 };
    static const WORD bits[8] = { 0x81, 0x42, 0x24, 0x18, 0x7E, 0x24, 0x43, 0x99 };
    static const DWORD rops[4] = { SRCCOPY, SRCAND, SRCINVERT, SRCPAINT };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), CW, CH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    HBITMAP bm[8], mono = CreateBitmap(8, 8, 1, 1, bits);
    HDC dc[8];                          /* two of each depth to draw on: by region, by rectangle */
    BYTE *px[8];
    HGDIOBJ old[8];
    HBRUSH brush[2] = { CreatePatternBrush(mono), CreateHatchBrush(HS_DIAGCROSS, RGB(200, 0, 0)) };
    HRGN comb = CreateRectRgn(0, 0, 0, 0), one = CreateRectRgn(0, 0, 0, 0);
    for (int i = 0; i < 256; i++)
        bi.c[i] = (RGBQUAD){ (BYTE)(i * 7), (BYTE)i, (BYTE)(i * 3), 0 };
    for (int i = 0; i < 8; i++) {
        bi.h.biBitCount = (WORD)(i < 6 ? 8 << (i >> 1) : i == 6 ? 8 : 24);      /* 8, 16, 32; then the sources */
        if (i == 6)
            bi.c[5].rgbRed = 1;         /* another table: its colours are looked up */
        dc[i] = CreateCompatibleDC(screen);
        bm[i] = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&px[i], NULL, 0);
        old[i] = SelectObject(dc[i], bm[i]);
        if (!dc[i] || !bm[i] || !old[i])
            fail(287, "comb setup");
        for (int k = 0; k < CW * CH * bi.h.biBitCount / 8; k++)
            px[i][k] = (BYTE)(i < 6 ? k * 5 : k * 7 ^ k >> 6);
    }
    RECT r[TEETH];
    for (int i = 0; i < TEETH; i++) {
        SetRect(&r[i], i * 3, i % 7, i * 3 + 1 + i % 2, CH - i % 5);
        SetRectRgn(one, r[i].left, r[i].top, r[i].right, r[i].bottom);
        CombineRgn(comb, comb, one, RGN_OR);
    }
    for (int d = 0; d < 6; d += 2)
        for (int op = 0; op < 11; op++) {
            for (int way = 0; way < 2; way++) {
                HDC to = dc[d + way];
                SetBkMode(to, op == 1 ? TRANSPARENT : OPAQUE);
                for (int i = 0; i < (way ? TEETH : 1); i++) {
                    if (way)
                        SetRectRgn(one, r[i].left, r[i].top, r[i].right, r[i].bottom);
                    HRGN g = way ? one : comb;
                    if (op < 2) {
                        FillRgn(to, g, brush[op]);
                    } else if (op == 2) {
                        InvertRgn(to, g);
                    } else {            /* some of it lies outside the source */
                        SelectClipRgn(to, g);
                        BitBlt(to, 2, 1, CW, CH, dc[op & 1 ? 6 : 7], 5, -2, rops[(op - 3) >> 1]);
                        SelectClipRgn(to, NULL);
                    }
                }
            }
            int same = 1;
            for (int i = 0; i < (CW * CH) << (d >> 1); i++)
                same &= px[d][i] == px[d + 1][i];
            if (!same) {
                char msg[60];
                wsprintfA(msg, "drawing %d through a region at %d bits", op, 8 << (d >> 1));
                fail(287, msg);
            }
        }
    for (int i = 0; i < 8; i++) {
        SelectObject(dc[i], old[i]);
        DeleteObject(bm[i]);
        DeleteDC(dc[i]);
    }
    for (int i = 0; i < 2; i++)
        DeleteObject(brush[i]);
    DeleteObject(mono);
    DeleteObject(comb);
    DeleteObject(one);
    bi.h.biWidth = 640;
    bi.h.biHeight = 480;
    bi.h.biBitCount = 24;
    for (int n = 0; n < 2; n++) {
        DWORD *q, set = 0;
        HBITMAP b = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&q, NULL, 0);
        if (!b)
            fail(287, "a large DIB section");
        for (int i = 0; i < 640 * 480 * 3 / 4; i += 64) {
            set |= q[i];
            q[i] = ~0u;
        }
        if (set || !DeleteObject(b))
            fail(287, "what a large DIB section begins with");
    }
}

/* Raster operations against their truth tables, bit by bit, under brushes of
 * one colour and of 8 pixels; the brush's pixels are those of PATCOPY. Then
 * GetDIBits from 8 bits against the bitmap's colour table. */
void test_mixes(HDC screen)
{
    enum { MW = 83, MH = 11, BYTES = (MW * 4) * MH };
    static const WORD bits[8] = { 0x81, 0x42, 0x24, 0x18, 0x7E, 0x24, 0x43, 0x99 };
    static const BYTE codes[] = { 0xB8, 0xE2, 0xCA, 0xC0, 0xFB, 0x33, 0x44, 0xBB, 0x96, 0x1B, 0x5A, 0xA0, 0x05, 0x69 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static BYTE was[BYTES];
    HBITMAP mono = CreateBitmap(8, 8, 1, 1, bits);
    HBRUSH brush[4] = { GetStockObject(WHITE_BRUSH), CreateSolidBrush(RGB(16, 7, 48)), CreatePatternBrush(mono), CreateHatchBrush(HS_BDIAGONAL, RGB(200, 0, 0)) };
    char msg[80];
    for (int i = 0; i < 256; i++)
        bi.c[i] = (RGBQUAD){ (BYTE)(i * 7), (BYTE)i, (BYTE)(i * 3), 0 };
    for (int by = 1; by <= 4; by++) {
        HDC dc[3];                      /* what is drawn on, the source, the brush */
        BYTE *px[3];
        HGDIOBJ old[3];
        int pitch = (MW * by + 3) & ~3;
        bi.h.biBitCount = (WORD)(by * 8);
        for (int i = 0; i < 3; i++) {
            dc[i] = CreateCompatibleDC(screen);
            old[i] = SelectObject(dc[i], CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&px[i], NULL, 0));
            if (!dc[i] || !old[i])
                fail(289, "raster operation setup");
            for (int k = 0; k < pitch * MH; k++)
                px[i][k] = by == 4 && (k & 3) == 3 ? 0 : (BYTE)(i ? k * 7 ^ k >> 5 : k * 5 ^ k >> 6);
        }
        SetBrushOrgEx(dc[0], 3, 2, NULL);
        SetBrushOrgEx(dc[2], 3, 2, NULL);
        for (unsigned op = 0; op < 4 * sizeof codes; op++) {
            int code = codes[op >> 2], x0 = (int)(op % 5), x1 = MW - (int)(op % 7);
            HGDIOBJ b = SelectObject(dc[0], brush[op & 3]);
            HGDIOBJ b2 = SelectObject(dc[2], brush[op & 3]);
            PatBlt(dc[2], 0, 0, MW, MH, PATCOPY);
            GdiFlush();
            CopyMemory(was, px[0], pitch * MH);
            BitBlt(dc[0], x0, 1, x1 - x0, MH - 1, dc[1], x0 + 1, 0, (DWORD)code << 16);
            GdiFlush();
            int bad = 0;
            for (int y = 0; y < MH; y++)
                for (int k = 0; k < MW * by; k++) {
                    int in = y && k >= x0 * by && k < x1 * by && k < (MW - 1) * by, want = 0;
                    if (by == 4 && (k & 3) == 3)
                        continue;
                    int d = was[y * pitch + k], p = px[2][y * pitch + k], from = in ? px[1][(y - 1) * pitch + k + by] : 0;
                    for (int j = 0; j < 8; j++)
                        want |= (code >> ((p >> j & 1) << 2 | (from >> j & 1) << 1 | (d >> j & 1)) & 1) << j;
                    if (!in && k >= x0 * by && k < x1 * by && y)
                        continue;       /* outside the source, or an operation without one */
                    bad += px[0][y * pitch + k] != (in ? want : d);
                }
            SelectObject(dc[0], b);
            SelectObject(dc[2], b2);
            if (bad) {
                wsprintfA(msg, "raster operation %x, brush %d at %d bits: %d bytes", code, op & 3, by * 8, bad);
                fail(289, msg);
            }
        }
        if (by == 1) {                  /* runs of a colour, then all kinds */
            static BYTE got[BYTES];
            for (int k = 0; k < pitch * MH; k++)
                px[0][k] = (BYTE)(k < pitch * 4 ? k / 13 : k * 89 ^ k >> 3);
            for (int to = 2; to <= 4; to++) {
                static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } o;
                int step = (MW * to + 3) & ~3, bad = 0;
                HBITMAP b = GetCurrentObject(dc[0], OBJ_BITMAP);
                o.h = bi.h;
                o.h.biBitCount = (WORD)(to * 8);
                if (GetDIBits(screen, b, 0, MH, got, (BITMAPINFO *)&o, DIB_RGB_COLORS) != MH)
                    fail(289, "GetDIBits");
                for (int y = 0; y < MH; y++)
                    for (int x = 0; x < MW; x++) {
                        RGBQUAD c = bi.c[px[0][y * pitch + x]];
                        const BYTE *g = got + y * step + x * to;
                        if (to == 2)
                            bad += *(const WORD *)g != (c.rgbRed >> 3 << 10 | c.rgbGreen >> 3 << 5 | c.rgbBlue >> 3);
                        else
                            bad += g[0] != c.rgbBlue || g[1] != c.rgbGreen || g[2] != c.rgbRed;
                    }
                if (bad) {
                    wsprintfA(msg, "GetDIBits from 8 bits to %d: %d pixels", to * 8, bad);
                    fail(289, msg);
                }
            }
        }
        for (int i = 0; i < 3; i++) {
            DeleteObject(SelectObject(dc[i], old[i]));
            DeleteDC(dc[i]);
        }
    }
    for (int i = 1; i < 4; i++)
        DeleteObject(brush[i]);
    DeleteObject(mono);
}

/* Windows 98 SE, 16-bit DIBs. A pixel encodes its source column and
 * row in adjacent nibbles. Check all words, including the clipped area. */
void test_stretch16(HDC screen)
{
    static const BYTE odd[] = { 1, 3, 5, 7, 9, 11 }, even[] = { 0, 2, 4, 6, 8, 10 };
    static const BYTE wide[] = { 0, 0, 1, 2, 2, 3, 4, 4, 5, 6, 6, 7 };
    static const BYTE tall[] = { 0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7 };
    static const BYTE x8[] = { 1, 2, 4, 5, 7, 8, 10, 11 }, y8[] = { 0, 2, 3, 5, 6, 8, 9, 11 };
    static const BYTE shifted[] = { 0, 0, 2, 4, 5, 7, 8, 10 }, extra[] = { 0, 1, 2, 3, 4, 5, 6, 7, 7 };
    static const struct sample_case {
        int mode, sw, sh, dw, dh, dx, clip, keep;
        DWORD rop;
        const BYTE *x, *y;
    } cases[] = {
        { BLACKONWHITE, 12, 12, 6, 6, 0, 0, 1, SRCCOPY, odd, odd },
        { BLACKONWHITE, 12, 12, 6, 6, 0, 0, 0, SRCINVERT, even, even },
        { WHITEONBLACK, 12, 12, 6, 6, 0, 0, 0, SRCINVERT, odd, odd },
        { COLORONCOLOR, 8, 8, 12, 12, 0, 0, 0, SRCINVERT, wide, tall },
        { COLORONCOLOR, 12, 12, 8, 8, 1, 0, 1, SRCCOPY, shifted, y8 },
        { HALFTONE, 12, 12, 8, 8, 1, 0, 0, SRCCOPY, x8, y8 },
        { BLACKONWHITE, 8, 8, 9, 9, 1, 0, 1, SRCINVERT, extra, extra },
        { BLACKONWHITE, 12, 8, 6, 12, 0, 1, 0, SRCINVERT, even, tall },
    };
    HDC src = CreateCompatibleDC(screen), dst = CreateCompatibleDC(screen);
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = {
        { sizeof(BITMAPINFOHEADER), 16, -16, 1, 16, BI_RGB, 0, 0, 0, 0, 0 }, { 0xF800, 0x7E0, 31 }
    };
    for (int rgb565 = 0; rgb565 <= 1; rgb565++) {
        WORD *s, *d;
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        HBITMAP a = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&s, NULL, 0);
        HBITMAP b = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&d, NULL, 0);
        HGDIOBJ os = SelectObject(src, a), od = SelectObject(dst, b);
        if (!src || !dst || !a || !b || !os || !od)
            fail(174, "16-bit stretch setup");
        for (int p = 0; p < 256; p++) s[p] = 0x8000 + p;
        for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            const struct sample_case *c = &cases[i];
            for (int p = 0; p < 256; p++) d[p] = 0x52A5;
            if (c->clip) IntersectClipRect(dst, 2, 1, 5, 10);
            if (!SetStretchBltMode(dst, c->mode) ||
                !StretchBlt(dst, c->dx, 0, c->dw, c->dh, src, 0, 0, c->sw, c->sh, c->rop))
                fail(174, "16-bit stretch operation");
            for (int p = 0; p < 256; p++) {
                int x = p % 16 - c->dx, y = p / 16;
                WORD want = 0x52A5;
                if (x >= 0 && x < c->dw && y < c->dh &&
                    (!c->clip || (x >= 2 && x < 5 && y >= 1 && y < 10))) {
                    WORD v = (rgb565 || c->keep ? 0x8000 : 0) | (c->y[y] << 4) | c->x[x];
                    want = c->rop == SRCCOPY ? v : want ^ v;
                }
                if (d[p] != want) {
                    char msg[96];
                    wsprintfA(msg, "RGB%d case %u at %d,%d got %x want %x", rgb565 ? 565 : 555, i, p % 16, y, d[p], want);
                    fail(175, msg);
                }
            }
            if (c->clip) SelectClipRgn(dst, NULL);
        }

        /* Even SRCCOPY within the bitmap uses the colour bits and reads
         * the original pixels throughout a genuine stretch. */
        WORD high = rgb565 ? 0x8000 : 0;
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        SetStretchBltMode(dst, COLORONCOLOR);
        if (!StretchBlt(dst, 0, 0, 12, 12, dst, 0, 0, 8, 8, SRCCOPY))
            fail(176, "in-place expansion");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = x < 12 && y < 12 ? high + 16 * tall[y] + wide[x] : 0x8000 + p;
            if (d[p] != want)
                fail(176, "in-place expansion read a changed pixel");
        }

        /* The hole splits the clip. Later pieces still need the original
         * source. Each 2x2 group reduces to its top left word by AND. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        SetStretchBltMode(dst, BLACKONWHITE);
        if (ExcludeClipRect(dst, 5, 4, 8, 6) == ERROR ||
            !StretchBlt(dst, 3, 2, 6, 6, dst, 0, 0, 12, 12, SRCINVERT))
            fail(177, "clipped in-place reduction");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16 - 3, y = p / 16 - 2;
            WORD want = 0x8000 + p;
            if (x >= 0 && x < 6 && y >= 0 && y < 6 && !(x >= 2 && x < 5 && y >= 2 && y < 4))
                want ^= high + 32 * y + 2 * x;
            if (d[p] != want)
                fail(177, "source or clip changed across reduction spans");
        }

        /* Moving up one row and growing in both directions distinguishes
         * the order of the right column, bottom row and final corner. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 5, 4, 8, 8, dst, 5, 5, 7, 7, SRCINVERT) ||
            d[10 * 16 + 12] != 0x17 || d[11 * 16 + 11] != 0 || d[11 * 16 + 12] != 0x80BC)
            fail(178, "one-pixel expansion order");

        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 8, 8, 6, 6, dst, -1, 0, 12, 12, SRCCOPY) ||
            d[8 * 16 + 8] != 0x8088 || d[8 * 16 + 9] != high)
            fail(179, "partial source group at bitmap edge");

        /* With a split clip, moving even an unscaled area down a row
         * can overwrite a later rectangle's source. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 7, 8, 10, 11) == ERROR ||
            !BitBlt(dst, 5, 6, 7, 7, dst, 5, 5, SRCCOPY))
            fail(180, "split clip setup");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            int copied = x >= 5 && x < 12 && y >= 6 && y < 13 && !(x >= 7 && x < 10 && y >= 8 && y < 11);
            if (d[p] != 0x8000 + p - (copied ? 16 : 0))
                fail(180, "BitBlt read a previous clip rectangle");
        }

        /* With a sign change, X reflects the sampled column but Y
         * reflects the destination row. Both negative starts count. */
        SetStretchBltMode(dst, COLORONCOLOR);
        for (int p = 0; p < 256; p++) d[p] = 0x52A5;
        if (!StretchBlt(dst, 1, 12, 12, -12, src, 8, 0, -8, 8, SRCCOPY))
            fail(181, "mirrored expansion");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = 0x52A5;
            if (x >= 1 && x <= 12 && y >= 1 && y <= 12)
                want = high + 16 * tall[12 - y] + 8 - wide[x - 1];
            if (d[p] != want)
                fail(181, "mirrored sample or destination origin");
        }

        /* Reversing a 2x2 group must preserve both columns for AND.
         * The hole must not disturb sampling or the original source. */
        SetStretchBltMode(dst, BLACKONWHITE);
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 1, 2, 4, 4) == ERROR ||
            !StretchBlt(dst, 0, 0, 6, 6, dst, 11, 11, -12, -12, SRCINVERT))
            fail(182, "mirrored reduction");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = 0x8000 + p;
            if (x < 6 && y < 6 && !(x >= 1 && x < 4 && y >= 2 && y < 4))
                want ^= high + 32 * (5 - y) + 2 * (5 - x);
            if (d[p] != want)
                fail(182, "mirrored source group or split clip");
        }

        /* Equal signed lengths use BitBlt origins. Changing one length
         * shifts both negative origins even without a reflection. */
        for (int p = 0; p < 256; p++) d[p] = 0;
        if (!StretchBlt(dst, 8, 0, -8, 1, src, 8, 0, -8, 1, SRCCOPY) ||
            d[0] != 0x8000 || d[7] != 0x8007 || d[8] != 0)
            fail(183, "equal negative widths");
        if (!StretchBlt(dst, 8, 1, -8, 1, src, 7, 0, -7, 1, SRCCOPY) ||
            d[16] != 0 || d[17] != 0x8001 || d[23] != 0x8007 || d[24] != 0x8007 || d[25] != 0)
            fail(184, "unequal negative widths");

        SetStretchBltMode(dst, WHITEONBLACK);
        if (!StretchBlt(dst, 3, 2, 1, 8, src, 13, 0, -14, 5, SRCCOPY) ||
            d[2 * 16 + 3] != high + 15 || d[9 * 16 + 3] != high + 79)
            fail(185, "reflected group reduced to one column");
        if (!StretchBlt(dst, 0, 2, 2, 1, src, 16, 0, -4, 1, SRCCOPY) ||
            d[32] != 0 || d[33] != high + 15)
            fail(186, "reflected group beyond the right edge");

        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 7, 0, -8, 1, dst, 0, 0, 8, 1, SRCCOPY))
            fail(187, "in-place reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != high + 7 - x)
                fail(187, "reflection read its own output");

        /* A one-pixel change still uses the full stretch sampler when
         * reflecting. Rounding X before reversing repeats column four. */
        static const BYTE reflected[] = { 6, 5, 4, 4, 3, 2, 1, 0 };
        static const BYTE reduced[] = { 0, 1, 2, 4, 5, 6, 7 };
        SetStretchBltMode(dst, COLORONCOLOR);
        if (!StretchBlt(dst, 8, 0, -8, 7, src, 0, 0, 7, 8, SRCCOPY))
            fail(188, "reflected one-pixel size change");
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 8; x++)
                if (d[y * 16 + x + 1] != high + 16 * reduced[y] + reflected[x])
                    fail(188, "one-pixel shortcut applied to reflection");

        /* Raw DIB heights describe memory order. For 16-bit transfers
         * SE measures the source rectangle from the bottom in either
         * orientation, including top-down input with a nonzero Y. */
        const BITMAPINFO *info = (const BITMAPINFO *)&bi;
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 2, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0x8060 || d[7 * 16 + 7] != 0x80D7)
            fail(189, "top-down DIB subrectangle");
        bi.h.biHeight = 16;
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 2, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0x8090 || d[7 * 16 + 7] != 0x8027)
            fail(189, "bottom-up DIB subrectangle");
        bi.h.biHeight = -16;

        /* Matching negative widths include the starting pixel for a
         * raw DIB, even though StretchBlt uses the BitBlt bounds. */
        for (int p = 0; p < 256; p++) d[p] = 0;
        if (StretchDIBits(dst, 8, 0, -8, 8, 8, 8, -8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0 || d[1] != 0x8001 || d[8] != 0x8008 || d[9] != 0)
            fail(190, "equal negative DIB widths");

        /* Only the positive SRCCOPY takes the packed path here.
         * SRCINVERT repeats the last column and drops the last row. */
        static const BYTE packed[] = { 0, 1, 2, 2, 3, 4, 5, 6 };
        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8)
            fail(191, "DIB stretch row count");
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 8; x++)
                if (d[y * 16 + x] != 0x8000 + 16 * reduced[y] + packed[x])
                    fail(191, "packed DIB one-pixel change");
        for (int p = 0; p < 256; p++) d[p] = 0x52A5;
        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCINVERT) != 8 ||
            d[3 * 16 + 3] != (0x52A5 ^ 0x8033) || d[6 * 16 + 7] != (0x52A5 ^ 0x8066))
            fail(192, "DIB raster operation one-pixel change");
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 14, 8, -8, s, info, DIB_RGB_COLORS, SRCCOPY) != -8 ||
            d[0] != high + 0xA0 || d[7 * 16 + 7] != high + 0x37)
            fail(193, "DIB negative height or scan count");

        /* The bits passed to StretchDIBits can be the destination DIB.
         * Mirroring reads the original row even at equal magnitudes. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (StretchDIBits(dst, 7, 0, -8, 1, 0, 15, 8, 1, d, info, DIB_RGB_COLORS, SRCCOPY) != 1)
            fail(194, "in-place DIB reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != high + 7 - x)
                fail(194, "DIB reflection read a changed word");

        /* An ordinary DIB copy can use earlier writes.
         * The clipped lower band reads row 8 before the middle spans
         * modify it, then row 10 reads the new row 9. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 7, 6, 10, 9) == ERROR ||
            StretchDIBits(dst, 5, 4, 8, 8, 3, 5, 8, 8, d, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[6 * 16 + 7] != 0x8067 || d[6 * 16 + 10] != 0x8058 ||
            d[9 * 16 + 7] != 0x8085 || d[10 * 16 + 7] != 0x8083)
            fail(195, "clipped DIB row order");
        SelectClipRgn(dst, NULL);

        /* In a packed reduction column 7 takes the original word
         * at 6 even though column 6 has just been written. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (StretchDIBits(dst, 5, 4, 6, 6, 3, 1, 12, 12, d, info, DIB_RGB_COLORS, SRCCOPY) != 12 ||
            d[4 * 16 + 5] != 0x8044 || d[4 * 16 + 6] != 0x8044 ||
            d[4 * 16 + 7] != 0x8046 || d[4 * 16 + 8] != 0x8048)
            fail(196, "packed DIB read order");

        /* SetDIBitsToDevice's source Y counts from the bottom, of a
         * top-down DIB too. */
        if (SetDIBitsToDevice(dst, 0, 0, 8, 8, 0, 2, 0, 16, s, info, DIB_RGB_COLORS) != 8 ||
            d[0] != 0x8060 || d[7 * 16 + 7] != 0x80D7)
            fail(197, "top-down scan-line transfer");

        /* Switch just the destination between RGB555 and RGB565.
         * A whole-row copy leaves the new low green bit clear, even
         * for white. The raster sampler repeats the old low bit. */
        bi.h.biCompression = rgb565 ? BI_RGB : BI_BITFIELDS;
        HBITMAP other = CreateDIBSection(screen, info, DIB_RGB_COLORS, (void **)&d, NULL, 0);
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        if (!other || !d || SelectObject(dst, other) != b || !SetStretchBltMode(dst, COLORONCOLOR))
            fail(198, "mixed 16-bit DIB setup");
        for (int p = 0; p < 256; p++) s[p] = 0xFC20 | (p & 15);
        s[15] = 0xFFFF;
        WORD copy = rgb565 ? 0x7E00 : 0xF840;
        WORD scaled = rgb565 ? 0x7E00 : 0xF860;
        if (!BitBlt(dst, 0, 0, 16, 1, src, 0, 0, SRCCOPY) ||
            d[0] != copy || d[15] != (rgb565 ? 0x7FFF : 0xFFDF))
            fail(198, "green bits on 16-bit BitBlt");

        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[3] != copy + 3 || d[7] != copy + 6)
            fail(199, "mixed DIB one-pixel shortcut");
        if (!StretchBlt(dst, 1, 0, 8, 8, src, 0, 0, 12, 12, SRCCOPY))
            fail(200, "mixed 16-bit reduction");
        for (int x = 0; x < 8; x++)
            if (d[1 + x] != scaled + x8[x])
                fail(200, "packed sampling during format conversion");
        for (int x = 0; x < 8; x++) d[x] = 0x52A5;
        if (StretchDIBits(dst, 7, 0, -8, 1, 0, 15, 8, 1, s, info, DIB_RGB_COLORS, SRCINVERT) != 1)
            fail(201, "mixed DIB reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != (0x52A5 ^ (scaled + 7 - x)))
                fail(201, "mixed DIB conversion before XOR");

        /* RGB555 stores one extra bit in an unscaled 32-bit transfer.
         * Stretching converts only the three colour channels. */
        BITMAPINFO wide_info = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
        DWORD *pixels;
        HBITMAP wide32 = CreateDIBSection(screen, &wide_info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
        if (!wide32 || !pixels || SelectObject(dst, wide32) != other)
            fail(202, "32-bit conversion setup");
        WORD word = rgb565 ? 0x0843 : 0x8443;
        DWORD rgb = rgb565 ? 0x0F081F : 0x0F101F;
        for (int p = 0; p < 256; p++) s[p] = word;
        if (!BitBlt(dst, 0, 0, 8, 8, src, 0, 0, SRCCOPY) ||
            pixels[0] != (rgb | (rgb565 ? 0 : 0x01000000)))
            fail(202, "spare bit on 16 to 32-bit copy");
        s[0] = 0;
        if (!BitBlt(src, 0, 0, 8, 8, dst, 0, 0, SRCCOPY) || s[0] != word)
            fail(203, "spare bit on 32 to 16-bit copy");

        /* The fourth byte follows the previous converted sample.
         * Position 4 follows a hidden pixel. Row 1 follows row 0. */
        pixels[3] = 0x12345678;
        if (ExcludeClipRect(dst, 2, 0, 4, 1) == ERROR ||
            !StretchBlt(dst, 0, 0, 12, 12, src, 0, 0, 8, 8, SRCCOPY) ||
            pixels[0] != rgb || pixels[1] != (rgb | 0x0F000000) || pixels[3] != 0x12345678 ||
            pixels[4] != (rgb | ((rgb & 0xFF00) << 16)) || pixels[16] != pixels[4])
            fail(204, "fourth byte across a clip and row boundary");
        SelectClipRgn(dst, NULL);

        /* Only the column added by the negative-width correction is
         * visible. The raw DIB call tests the original bounds first. */
        pixels[42] = 0;
        if (IntersectClipRect(dst, 10, 2, 16, 16) == ERROR ||
            StretchDIBits(dst, 10, 2, -7, 11, 0, 8, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            pixels[42] != 0 || !StretchBlt(dst, 10, 2, -7, 11, src, 0, 0, 8, 8, SRCCOPY) ||
            (pixels[42] & 0xFFFFFF) != rgb)
            fail(207, "clipping a negative width before conversion");
        SelectClipRgn(dst, NULL);

        /* A 13-pixel BGR row has one padding byte. */
        wide_info.bmiHeader.biWidth = 13;
        wide_info.bmiHeader.biBitCount = 24;
        BYTE *bytes;
        HBITMAP wide24 = CreateDIBSection(screen, &wide_info, DIB_RGB_COLORS, (void **)&bytes, NULL, 0);
        if (!wide24 || !bytes || SelectObject(dst, wide24) != wide32)
            fail(205, "24-bit conversion setup");
        bytes[39] = 0xA5;
        s[1] = 0;
        if (StretchDIBits(dst, 1, 0, 12, 12, 0, 8, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            bytes[3] != 31 || bytes[4] != (rgb565 ? 8 : 16) || bytes[5] != 15 ||
            bytes[6] != 31 || bytes[9] != 0 || bytes[39] != 0xA5 || bytes[43] != 31)
            fail(205, "24-bit stretch or padding");
        if (!SetStretchBltMode(src, COLORONCOLOR) ||
            StretchDIBits(src, 0, 0, 8, 8, 1, 4, 12, 12, bytes, &wide_info, DIB_RGB_COLORS, SRCCOPY) != 12 ||
            s[0] != (word & 0x7FFF) || s[1] != 0 || s[2] != (word & 0x7FFF))
            fail(206, "24-bit reduction to 16 bits");
        SelectObject(dst, od);
        DeleteObject(wide24);
        DeleteObject(wide32);

        SelectObject(src, os);
        DeleteObject(other);
        DeleteObject(a);
        DeleteObject(b);
    }
    DeleteDC(src);
    DeleteDC(dst);
}

void test_pixel_colours(HDC screen)
{
    test_system_palette(screen, 1);
    PALETTEENTRY pal[256];
    if (GetSystemPaletteEntries(screen, 0, 256, pal) != 256)
        fail(153, "read desktop palette");
    /* Samples from SE include a red rollover, a blue step and the
     * index of the marker in the fullscreen Flip comparison. */
    static const struct { BYTE index, r, g, b; } colours[] = {
        { 10, 95, 63, 63 }, { 15, 255, 63, 63 }, { 16, 63, 95, 63 },
        { 34, 191, 159, 63 }, { 58, 63, 63, 95 }, { 245, 223, 223, 191 },
    };
    for (unsigned i = 0; i < sizeof colours / sizeof colours[0]; i++) {
        PALETTEENTRY p = pal[colours[i].index];
        if (p.peRed != colours[i].r || p.peGreen != colours[i].g || p.peBlue != colours[i].b)
            fail(153, "initial desktop colours");
    }

    HDC src = CreateCompatibleDC(screen), dst = CreateCompatibleDC(screen);
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = { 0 };
    bi.h.biSize = sizeof bi.h;
    bi.h.biPlanes = 1;
    bi.h.biWidth = 4;
    bi.h.biHeight = -1;
    bi.h.biBitCount = 32;
    DWORD *out;
    HBITMAP wide = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&out, NULL, 0);
    HGDIOBJ old = SelectObject(dst, wide);
    if (!src || !wide || !old)
        fail(154, "32-bit pixel test bitmap");
    test_system_palette(src, 1);        /* fresh compatible DC */
    test_system_palette(dst, 0);        /* DIB selected on an indexed screen */
    bi.h.biHeight = -4;
    for (int rgb565 = 0; rgb565 <= 1; rgb565++) {
        bi.h.biBitCount = 16;
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        bi.masks[0] = 0xF800; bi.masks[1] = 0x7E0; bi.masks[2] = 31;
        WORD *bits;
        HBITMAP bmp = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        HGDIOBJ prev = SelectObject(src, bmp);
        if (!bmp || !prev)
            fail(154, "16-bit pixel test bitmap");
        bits[0] = rgb565 ? 0x0843 : 0x0443;     /* channel values 1, 2, 3 */
        bits[1] = 0;
        bits[2] = rgb565 ? 0xFFFF : 0x7FFF;
        check_pixel(155, src, 0, 0, RGB(16, rgb565 ? 12 : 24, 32), "read 16-bit pixel");
        check_pixel(155, src, 1, 0, RGB(0, 0, 0), "black");
        check_pixel(155, src, 2, 0, RGB(255, 255, 255), "white");
        COLORREF want = RGB(0, rgb565 ? 8 : 0, 16);
        if (SetPixel(src, 3, 0, RGB(11, 6, 12)) != want || bits[3] != (rgb565 ? 0x21 : 1) ||
            GetNearestColor(src, RGB(11, 6, 12)) != want)
            fail(156, "16-bit colour thresholds");
        check_pixel(156, src, 3, 0, want, "16-bit colour after SetPixel");
        if (!BitBlt(dst, 0, 0, 1, 1, src, 0, 0, SRCCOPY) || out[0] != (rgb565 ? 0x0F081F : 0x0F101F))
            fail(157, "16 to 32 bit copy");
        out[0] = 0x080808;
        if (!BitBlt(src, 0, 0, 1, 1, dst, 0, 0, SRCCOPY) || bits[0] != (rgb565 ? 0x0841 : 0x0421))
            fail(157, "32 to 16 bit copy");
        test_brush16(src, bits, rgb565, (BITMAPINFO *)&bi);
        SelectObject(src, prev);
        DeleteObject(bmp);
    }
    SelectObject(dst, old);
    DeleteObject(wide);
    DeleteDC(src);
    DeleteDC(dst);
    note("desktop palette and 16-bit pixels: PASS");
}

/* InvertRect, DrawFocusRect and PatBlt that combines a colour with the
 * pixels, in DIB sections of every depth: each pixel of the bitmap against
 * the rule, through a region too. The dots of the frame and its odd sizes
 * are Windows 98 SE's (INVPROBE prints the same sums there). */
static DWORD raw_pixel(const BYTE *bits, int pitch, int bpp, int x, int y)
{
    const BYTE *p = bits + y * pitch;
    switch (bpp) {
    case 1: return p[x >> 3] >> (7 - (x & 7)) & 1;
    case 4: return x & 1 ? p[x >> 1] & 15u : p[x >> 1] >> 4;
    case 8: return p[x];
    case 16: return ((const WORD *)p)[x] & 0x7FFFu;
    case 24: return p[x * 3] | (DWORD)p[x * 3 + 1] << 8 | (DWORD)p[x * 3 + 2] << 16;
    default: return ((const DWORD *)p)[x] & 0xFFFFFF;
    }
}

/* how many of a frame's four lines go through a pixel, by its dots */
static int frame_hits(const RECT *r, int x, int y)
{
    int row = x >= r->left && x < r->right, n = 0;
    if (r->left > r->right || r->top >= r->bottom || !((x + y) & 1))
        return 0;
    int from = min(r->top + 1, r->bottom - 1), to = max(r->top + 1, r->bottom - 1);
    n += row && y == r->top;
    n += row && y == r->bottom - 1;
    n += x == r->left && y >= from && y < to;
    n += x == r->right - 1 && y >= from && y < to;
    return n;
}

void test_inverting(HDC screen)
{
    enum { W = 71, H = 40 };
    static const RECT rects[] = {
        { 0, 0, 71, 40 }, { 1, 2, 70, 39 }, { 3, 1, 42, 9 }, { 5, 5, 6, 30 }, { 7, 5, 9, 30 }, { 8, 5, 12, 30 }, { 9, 3, 24, 4 },
        { 17, 3, 58, 5 }, { 30, 10, 31, 11 }, { 33, 10, 34, 10 }, { 40, 12, 40, 20 }, { 50, 12, 44, 20 }, { -5, 20, 20, 60 }, { 60, 20, 90, 33 },
    };
    static const BYTE depths[] = { 1, 4, 8, 16, 24, 32 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    static BYTE before[W * 4 * H + 4 * H];
    HRGN g = CreateRectRgn(2, 1, 66, 33), hole = CreateRectRgn(13, 6, 29, 21);
    CombineRgn(g, g, hole, RGN_DIFF);
    HDC dc = CreateCompatibleDC(screen);
    HBRUSH b = CreateSolidBrush(RGB(8, 24, 200));
    for (unsigned k = 0; k < sizeof depths; k++) {
        int bpp = depths[k], pitch = (W * bpp + 31) / 32 * 4, bad = 0;
        DWORD all = bpp == 16 ? 0x7FFF : bpp >= 24 ? 0xFFFFFF : (1u << bpp) - 1;
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = W;
        bi.h.biHeight = -H;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = (WORD)bpp;
        for (int i = 0; i < 256; i++) {     /* black first, white last */
            int v = bpp > 8 ? 0 : i * 255 / (int)all;
            bi.c[i].rgbRed = bi.c[i].rgbGreen = bi.c[i].rgbBlue = (BYTE)v;
        }
        BYTE *bits;
        HBITMAP bm = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        HGDIOBJ old = SelectObject(dc, bm), ob = SelectObject(dc, b);
        DWORD solid = bpp == 24 || bpp == 32 ? 0x0818C8 : 0;
        for (unsigned i = 0; bm && i < sizeof rects / sizeof rects[0] * 6; i++) {
            const RECT *r = &rects[i / 6];
            int kind = (int)(i % 3), clip = i % 6 >= 3;
            if (kind == 2 && !solid)
                continue;
            for (int n = 0; n < pitch * H; n++)
                bits[n] = (BYTE)(n * 37 + (n >> 5));
            for (int y = 0; y < H; y++)
                for (int x = 0; bpp == 32 && x < W; x++)
                    bits[y * pitch + x * 4 + 3] = 0;
            memcpy(before, bits, (unsigned)(pitch * H));
            SelectClipRgn(dc, clip ? g : NULL);
            if (kind == 0)
                InvertRect(dc, r);
            else if (kind == 1)
                DrawFocusRect(dc, r);
            else
                PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, PATINVERT);
            GdiFlush();
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int in = x >= min(r->left, r->right) && x < max(r->left, r->right) && y >= r->top && y < r->bottom;
                    DWORD change = kind == 1 ? (frame_hits(r, x, y) & 1 ? all : 0) : !in ? 0 : kind ? solid : all;
                    if (clip && !PtInRegion(g, x, y))
                        change = 0;
                    bad += raw_pixel(bits, pitch, bpp, x, y) != (raw_pixel(before, pitch, bpp, x, y) ^ change);
                }
            if (bad) {
                fail(279, kind == 0 ? "InvertRect" : kind == 1 ? "DrawFocusRect" : "PATINVERT");
                break;
            }
        }
        if (!bm)
            fail(279, "DIB section");
        SelectClipRgn(dc, NULL);
        SelectObject(dc, ob);
        SelectObject(dc, old);
        DeleteObject(bm);
    }
    DeleteObject(b);
    DeleteObject(g);
    DeleteObject(hole);
    DeleteDC(dc);
}

static void zero(void *p, int n)
{
    for (volatile BYTE *b = p; n--; )
        *b++ = 0;
}

/* The entry of t nearest to a colour, the first one on a tie */
static int nearest_entry(const RGBQUAD *t, int r, int g, int b)
{
    int best = 0;
    DWORD least = ~0u;
    for (int i = 0; i < 256; i++) {
        int dr = r - t[i].rgbRed, dg = g - t[i].rgbGreen, db = b - t[i].rgbBlue;
        DWORD d = (DWORD)(dr * dr + dg * dg + db * db);
        if (d < least)
            least = d, best = i;
    }
    return best;
}

/* Pictures brought to 8 bits with other colours, as Windows 98 SE does
 * (docs/cleanroom/colours.md, "8 bits with a colour table") */
void test_other_colours(HDC screen)
{
    enum { SIDE = 48 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } to, from;
    static const int depths[] = { 16, 24, 32, 8 };
    HDC dst = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
    DWORD seed = 7;
#define NEXT (seed = seed * 1103515245 + 12345, (BYTE)(seed >> 16))
    zero(&to, sizeof to);
    to.h.biSize = sizeof to.h;
    to.h.biWidth = SIDE;
    to.h.biHeight = -SIDE;
    to.h.biPlanes = 1;
    to.h.biBitCount = 8;
    from.h = to.h;
    for (int i = 0; i < 256; i++)
        from.c[i].rgbRed = NEXT, from.c[i].rgbGreen = NEXT, from.c[i].rgbBlue = NEXT;
    BYTE *d, *s;
    HBITMAP db = CreateDIBSection(dst, (BITMAPINFO *)&to, DIB_RGB_COLORS, (void **)&d, NULL, 0);
    HGDIOBJ od = SelectObject(dst, db);
    for (int k = 0; k < 4; k++) {
        int bpp = depths[k], pitch = (SIDE * bpp + 31) / 32 * 4;
        from.h.biBitCount = (WORD)bpp;
        HBITMAP sb = CreateDIBSection(src, (BITMAPINFO *)&from, DIB_RGB_COLORS, (void **)&s, NULL, 0);
        HGDIOBJ os = SelectObject(src, sb);
        for (int i = 0; i < pitch * SIDE; i++)
            s[i] = bpp == 32 && i % 4 == 3 ? 0 : NEXT;
        for (int way = 0; way < 6; way++) {     /* each with a table of its own */
            for (int i = 0; i < 256; i++) {
                to.c[i].rgbRed = way == 1 ? (BYTE)i : (BYTE)(NEXT & (way == 2 ? 0xC0 : 0xFF));
                to.c[i].rgbGreen = way == 1 ? (BYTE)i : (BYTE)(NEXT & (way == 2 ? 0xC0 : 0xFF));
                to.c[i].rgbBlue = way == 1 ? (BYTE)i : (BYTE)(NEXT & (way == 2 ? 0xC0 : 0xFF));
            }
            SetDIBColorTable(dst, 0, 256, to.c);
            zero(d, SIDE * SIDE);
            if (way == 0 || way == 1)
                BitBlt(dst, 0, 0, SIDE, SIDE, src, 0, 0, SRCCOPY);
            else if (way == 2)
                BitBlt(dst, 0, 0, SIDE, SIDE, src, 0, 0, SRCPAINT);
            else if (way == 3)
                SetDIBitsToDevice(dst, 0, 0, SIDE, SIDE, 0, 0, 0, SIDE, s, (BITMAPINFO *)&from, DIB_RGB_COLORS);
            else if (way == 4)
                StretchDIBits(dst, 0, 0, SIDE, SIDE, 0, 0, SIDE, SIDE, s, (BITMAPINFO *)&from, DIB_RGB_COLORS, SRCCOPY);
            else
                SetDIBits(dst, db, 0, SIDE, s, (BITMAPINFO *)&from, DIB_RGB_COLORS);
            GdiFlush();
            int bad = 0;
            for (int y = 0; y < SIDE; y++)
                for (int x = 0; x < SIDE; x++) {
                    DWORD v = raw_pixel(s, pitch, bpp, x, y);
                    int r = (int)(v >> 16) & 255, g = (int)(v >> 8) & 255, b = (int)v & 255;
                    if (bpp == 16)
                        r = (int)(v >> 10 & 31) << 3, g = (int)(v >> 5 & 31) << 3, b = (int)(v & 31) << 3;
                    if (bpp == 8)
                        r = from.c[v].rgbRed, g = from.c[v].rgbGreen, b = from.c[v].rgbBlue;
                    else
                        r = (r & 0xF8) | 4, g = (g & 0xF8) | 4, b = (b & 0xF8) | 4;
                    bad += d[y * SIDE + x] != nearest_entry(to.c, r, g, b);
                }
            if (bad) {
                char m[80];
                wsprintfA(m, "%d bits to 8 with other colours, way %d: %d pixels", bpp, way, bad);
                fail(280, m);
            }
        }
        SelectObject(src, os);
        if (bpp > 8) {                          /* 3, 3 and 2 bits, in a table for it */
            int bad = 0;
            to.h.biBitCount = 8;
            zero(d, SIDE * SIDE);
            static BYTE got[SIDE * SIDE];
            if (GetDIBits(screen, sb, 0, SIDE, got, (BITMAPINFO *)&to, DIB_RGB_COLORS) != SIDE)
                bad = 1;
            for (int y = 0; y < SIDE; y++)
                for (int x = 0; x < SIDE; x++) {
                    DWORD v = raw_pixel(s, pitch, bpp, x, y);
                    if (bpp == 16)
                        v = (v >> 10 & 31) << 19 | (v >> 5 & 31) << 11 | (v & 31) << 3;
                    bad += got[y * SIDE + x] != ((v >> 16 & 0xE0) | (v >> 11 & 0x1C) | (v >> 6 & 3));
                }
            if (bad || to.c[0x7E].rgbRed != 96 || to.c[0x7E].rgbGreen != 255 || to.c[0x7E].rgbBlue != 128)
                fail(280, "GetDIBits to 8 bits");
        }
        DeleteObject(sb);
    }
    SelectObject(dst, od);
    DeleteObject(db);
    DeleteDC(dst);
    DeleteDC(src);
}

/* GetDIBits to one bit, and its table with DIB_PAL_COLORS and in a core
 * header, as Windows 98 SE (docs/cleanroom/colours.md, "GetDIBits") */
void test_dib_words(HDC screen)
{
    enum { SIDE = 48 };
    static const int depths[] = { 16, 24, 32, 8 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } to, from;
    static struct { BITMAPINFOHEADER h; WORD w[257]; } words;
    static struct { BITMAPCOREHEADER h; BYTE c[2][3], after; } core;
    static struct { WORD version, n; PALETTEENTRY e[40]; } lp;
    static BYTE got[SIDE * SIDE], same[SIDE * SIDE];
    HDC dc = CreateCompatibleDC(screen);
    DWORD seed = 11;
    BYTE *s;
    zero(&from, sizeof from);
    from.h.biSize = sizeof from.h;
    from.h.biWidth = SIDE;
    from.h.biHeight = -SIDE;
    from.h.biPlanes = 1;
    lp.version = 0x300;
    lp.n = 40;
    for (int i = 0; i < 256; i++)
        from.c[i].rgbRed = NEXT, from.c[i].rgbGreen = NEXT, from.c[i].rgbBlue = NEXT;
    for (int i = 0; i < 40; i++)
        lp.e[i].peRed = NEXT, lp.e[i].peGreen = NEXT, lp.e[i].peBlue = NEXT;
    HPALETTE own = CreatePalette((LOGPALETTE *)&lp);
    HGDIOBJ old = SelectPalette(dc, own, FALSE);
    for (int k = 0; k < 4; k++) {
        int bpp = depths[k], pitch = (SIDE * bpp + 31) / 32 * 4, bad = 0;
        char m[80];
        from.h.biBitCount = (WORD)bpp;
        HBITMAP b = CreateDIBSection(dc, (BITMAPINFO *)&from, DIB_RGB_COLORS, (void **)&s, NULL, 0);
        for (int i = 0; i < pitch * SIDE; i++)
            s[i] = NEXT;
        to.h = from.h;
        to.h.biBitCount = 1;
        if (GetDIBits(dc, b, 0, SIDE, got, (BITMAPINFO *)&to, DIB_RGB_COLORS) != SIDE || to.c[0].rgbRed || to.c[1].rgbRed != 255)
            bad = 1;
        for (int y = 0; y < SIDE; y++)
            for (int x = 0; x < SIDE; x++) {
                DWORD v = raw_pixel(s, pitch, bpp, x, y);
                int white;
                if (bpp == 8)
                    white = from.c[v].rgbRed + from.c[v].rgbGreen + from.c[v].rgbBlue >= 383;
                else if (bpp == 16)
                    white = (v >> 10 & 31) + 2 * (v >> 5 & 31) + (v & 31) >= 60;
                else
                    white = (v >> 16 & 255) + 2 * (v >> 8 & 255) + (v & 255) >= 508;
                bad += (got[y * 8 + x / 8] >> (7 - x % 8) & 1) != white;    /* rows of 8 bytes */
            }
        if (bad) {
            wsprintfA(m, "%d bits to one: %d pixels", bpp, bad);
            fail(282, m);
        }
        for (int bits = 1; bits <= 8; bits += bits == 1 ? 3 : 4) {
            int n = 1 << bits, size = (SIDE * bits + 31) / 32 * 4 * SIDE;
            to.h = words.h = from.h;
            to.h.biBitCount = words.h.biBitCount = (WORD)bits;
            words.w[n] = 0xBEEF;
            bad = GetDIBits(dc, b, 0, SIDE, got, (BITMAPINFO *)&to, DIB_RGB_COLORS) != SIDE ||
                  GetDIBits(dc, b, 0, SIDE, same, (BITMAPINFO *)&words, DIB_PAL_COLORS) != SIDE || words.w[n] != 0xBEEF;
            for (int i = 0; i < size; i++)
                bad += got[i] != same[i];
            for (int i = 0; bits == 4 && bpp > 8 && i < SIDE * SIDE; i++) {     /* the nearest by the upper five bits */
                DWORD v = raw_pixel(s, pitch, bpp, i % SIDE, i / SIDE), least = ~0u, mine = 0;
                int up = bpp == 16 ? 0 : 3, wide = bpp == 16 ? 5 : 8, at = got[i / SIDE * (SIDE / 2) + i % SIDE / 2] >> (i & 1 ? 0 : 4) & 15;
                int r = v >> (2 * wide + up) & 31, g = v >> (wide + up) & 31, b5 = v >> up & 31;
                for (int k = 0; k < 16; k++) {
                    int dr = r - (to.c[k].rgbRed >> 3), dg = g - (to.c[k].rgbGreen >> 3), db = b5 - (to.c[k].rgbBlue >> 3);
                    DWORD d = (DWORD)(dr * dr + dg * dg + db * db);
                    if (d < least)
                        least = d;
                    if (k == at)
                        mine = d;
                }
                bad += mine != least;
            }
            for (int i = 0; i < n; i++)
                bad += words.w[i] != GetNearestPaletteIndex(own, RGB(to.c[i].rgbRed, to.c[i].rgbGreen, to.c[i].rgbBlue));
            if (bad) {
                wsprintfA(m, "%d bits to %d with DIB_PAL_COLORS: %d", bpp, bits, bad);
                fail(282, m);
            }
        }
        core.h.bcSize = sizeof core.h;
        core.h.bcWidth = core.h.bcHeight = SIDE;
        core.h.bcPlanes = core.h.bcBitCount = 1;
        core.after = 0x5A;
        if (GetDIBits(dc, b, 0, SIDE, got, (BITMAPINFO *)&core, DIB_RGB_COLORS) != SIDE || core.c[0][0] || core.c[1][0] != 255 ||
            core.c[1][2] != 255 || core.after != 0x5A)
            fail(282, "GetDIBits with a core header");
        if (GetDIBits(dc, b, 0, SIDE, got, (BITMAPINFO *)&to, 2))
            fail(282, "GetDIBits with a usage there is not");
        /* the screen's format as OpenGL drivers ask for it: the header,
         * and with a second call its masks */
        struct { BITMAPINFOHEADER h; DWORD mask[256]; } own_format = { .h = { .biSize = sizeof own_format.h } };
        int deep = bpp == 16 || bpp == 32;
        if (GetDIBits(dc, b, 0, 1, NULL, (BITMAPINFO *)&own_format, DIB_RGB_COLORS) != SIDE || own_format.h.biBitCount != bpp ||
            own_format.h.biCompression != (DWORD)(deep ? BI_BITFIELDS : BI_RGB))
            fail(282, "GetDIBits: the header of a bitmap");
        own_format.h.biHeight = 1;
        SetLastError(0);
        if (GetDIBits(dc, b, 0, 0, NULL, (BITMAPINFO *)&own_format, DIB_RGB_COLORS) || GetLastError() != ERROR_INVALID_PARAMETER ||
            (deep && (own_format.mask[0] | own_format.mask[1] | own_format.mask[2]) != (bpp == 32 ? 0xFFFFFFu : 0x7FFFu) &&
             (own_format.mask[0] | own_format.mask[1] | own_format.mask[2]) != 0xFFFF))
            fail(282, "GetDIBits: the masks of a bitmap");
        own_format.h.biBitCount = 0;
        own_format.h.biWidth = 5;
        if (GetDIBits(dc, b, 0, 1, got, (BITMAPINFO *)&own_format, DIB_RGB_COLORS) || own_format.h.biWidth != 5)
            fail(282, "GetDIBits: pixels without a depth");
        DeleteObject(b);
    }
#undef NEXT
    SelectPalette(dc, old, FALSE);
    DeleteObject(own);
    DeleteDC(dc);
}

static HWND pal_from;
static int pal_heard;

static LRESULT CALLBACK pal_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PALETTECHANGED)
        pal_from = (HWND)w, pal_heard++;
    return DefWindowProcA(h, m, w, l);
}

/* A palette realized in the active window: PALETTERGB finds the entry
 * nearest to the colour itself (InstallShield's background and a colour of
 * its wizard's picture share a 15-bit cell), the other windows hear of the
 * change once, and a window behind changes nothing. As PALPROBE /W shows on
 * Windows 98 SE. */
void test_palette_windows(void)
{
    static struct { WORD version, n; PALETTEENTRY e[3]; } lp = { 0x300, 3, { { 0, 135, 135, 0 }, { 0, 128, 129, 0 }, { 9, 9, 200, 0 } } };
    static const COLORREF ask[] = { 0x02000000 | RGB(0, 128, 129), 0x02000000 | RGB(0, 135, 135), 0x02000000 | RGB(0, 130, 130) };
    static const COLORREF want[] = { RGB(0, 128, 129), RGB(0, 135, 135), RGB(0, 128, 129) };
    WNDCLASSA wc = { 0 };
    char b[100];
    wc.lpfnWndProc = pal_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "GUITEST palette";
    RegisterClassA(&wc);
    HWND behind = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP | WS_VISIBLE, 200, 20, 40, 40, NULL, NULL, wc.hInstance, NULL);
    HWND hidden = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP, 200, 20, 40, 40, NULL, NULL, wc.hInstance, NULL);
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 20, 20, 40, 40, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(w);
    pump();
    HPALETTE p = CreatePalette((LOGPALETTE *)&lp);
    lp.e[0].peRed = 77;
    HPALETTE other = CreatePalette((LOGPALETTE *)&lp);
    HDC dc = GetDC(w), back = GetDC(behind);
    HPALETTE old = SelectPalette(dc, p, FALSE);
    pal_heard = 0;
    UINT n = RealizePalette(dc), again = RealizePalette(dc);
    if (n != 3 || again || pal_heard != 2 || pal_from != w) {
        wsprintfA(b, "RealizePalette %u, %u: %d messages from %p, not 2 from %p", n, again, pal_heard, pal_from, w);
        fail(300, b);
    }
    for (int i = 0; i < 3; i++) {
        RECT r = { 4, 4, 12, 12 };
        HBRUSH br = CreateSolidBrush(ask[i]);
        FillRect(dc, &r, br);
        DeleteObject(br);
        COLORREF got = GetPixel(dc, 6, 6);
        if (got != want[i] || GetNearestColor(dc, ask[i]) != want[i]) {
            wsprintfA(b, "brush %08lX with a palette is %06lX, not %06lX", ask[i], got, want[i]);
            fail(300, b);
        }
    }
    HPALETTE back_old = SelectPalette(back, other, FALSE);
    PALETTEENTRY e[256], after[256];
    GetSystemPaletteEntries(dc, 0, 256, e);
    n = RealizePalette(back);
    again = RealizePalette(back);
    GetSystemPaletteEntries(dc, 0, 256, after);
    if (n != 3 || again || pal_heard != 2 || palette_hash(e, 256) != palette_hash(after, 256)) {
        wsprintfA(b, "RealizePalette behind the active window: %u, %u, %d messages", n, again, pal_heard);
        fail(300, b);
    }
    SelectPalette(back, back_old, FALSE);
    SelectPalette(dc, old, FALSE);
    ReleaseDC(behind, back);
    ReleaseDC(w, dc);
    DeleteObject(p);
    DeleteObject(other);
    DestroyWindow(w);
    DestroyWindow(behind);
    DestroyWindow(hidden);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    RECT all = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    RedrawWindow(NULL, &all, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

/* A window with holes copied onto itself: every visible pixel is one of
 * before, whichever way it all moves */
void test_copy_around(void)
{
    enum { WIDE = 160, HIGH = 120 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    static const POINT by[] = { { 0, -7 }, { 0, 7 }, { 9, 0 }, { -9, 0 }, { 6, 5 }, { -6, 5 }, { 6, -5 }, { -6, -5 } };
    static const RECT holes[] = { { 40, 30, 90, 70 }, { 70, 50, 120, 100 }, { 10, 80, 30, 110 } };
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, 20, 20, WIDE, HIGH, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);
    for (int i = 0; i < 3; i++)
        CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, holes[i].left, holes[i].top, holes[i].right - holes[i].left,
                        holes[i].bottom - holes[i].top, w, NULL, GetModuleHandleA(NULL), NULL);
    pump();
    HDC dc = GetDC(w), m = CreateCompatibleDC(dc);
    zero(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = WIDE;
    bi.h.biHeight = -HIGH;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 24;
    static BYTE was[WIDE * HIGH * 3];
    BYTE *now;
    HBITMAP b = CreateDIBSection(m, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&now, NULL, 0);
    HGDIOBJ old = SelectObject(m, b);
    DWORD seed = 3;
    for (int i = 0; i < WIDE * HIGH * 3; i++)       /* the eight bright colours */
        seed = seed * 1103515245 + 12345, was[i] = seed & 0x100000 ? 255 : 0;
    for (int k = 0; k < 8; k++) {
        int dx = by[k].x, dy = by[k].y, bad = 0;
        SetDIBitsToDevice(dc, 0, 0, WIDE, HIGH, 0, 0, 0, HIGH, was, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        BitBlt(dc, dx, dy, WIDE, HIGH, dc, 0, 0, SRCCOPY);
        BitBlt(m, 0, 0, WIDE, HIGH, dc, 0, 0, SRCCOPY);
        GdiFlush();
        for (int y = 0; y < HIGH; y++)
            for (int x = 0; x < WIDE; x++) {
                int fx = x - dx, fy = y - dy, hidden = fx < 0 || fy < 0 || fx >= WIDE || fy >= HIGH;
                POINT p = { x, y }, q = { fx, fy };
                for (int i = 0; i < 3; i++)
                    hidden |= PtInRect(&holes[i], p) || PtInRect(&holes[i], q);
                if (!hidden)
                    for (int c = 0; c < 3; c++)
                        bad += now[(y * WIDE + x) * 3 + c] != was[(fy * WIDE + fx) * 3 + c];
            }
        if (bad) {
            char t[80];
            wsprintfA(t, "a window with holes moved by %d, %d: %d wrong", dx, dy, bad);
            fail(281, t);
        }
    }
    SelectObject(m, old);
    DeleteObject(b);
    DeleteDC(m);
    ReleaseDC(w, dc);
    DestroyWindow(w);
    pump();
}

/* Rectangles of a window in the screen's corner copied to other places, also
 * from beyond the screen's edges, and between them 8-bit pictures with a colour
 * table of their own, at all places in a dword: against the same on an array */
void test_screen_copies(void)
{
    enum { WIDE = 160, HIGH = 40, PW = 90, PH = 6 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi, see;
    static BYTE is[HIGH][WIDE], was[HIGH][WIDE], from[PH][(PW + 3) & ~3];
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, WIDE, HIGH, NULL, NULL, GetModuleHandleA(NULL), NULL);
    pump();
    HDC dc = GetDC(w), m = CreateCompatibleDC(dc);
    BYTE *now;
    see.h = (BITMAPINFOHEADER){ sizeof see.h, WIDE, -HIGH, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    HBITMAP b = CreateDIBSection(m, (BITMAPINFO *)&see, DIB_RGB_COLORS, (void **)&now, NULL, 0);
    if (!w || !dc || !m || !b)
        fail(299, "copies on the screen: setup");
    HGDIOBJ old = SelectObject(m, b);
    bi.h = (BITMAPINFOHEADER){ sizeof bi.h, PW, -PH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 };
#define COLOUR_OF(i) (((i) * 5 + ((i) >> 4) + 3) & 7)     /* the eight bright colours, a bit for a channel */
    for (int i = 0; i < 256; i++) {
        const int c = COLOUR_OF(i);
        bi.c[i] = (RGBQUAD){ (BYTE)(c & 1 ? 255 : 0), (BYTE)(c & 2 ? 255 : 0), (BYTE)(c & 4 ? 255 : 0), 0 };
    }
    PatBlt(dc, 0, 0, WIDE, HIGH, BLACKNESS);
    DWORD seed = 5;
#define BELOW(n) (int)((seed = seed * 1103515245 + 12345, seed >> 16 & 0x7FFF) % (DWORD)(n))
    for (int k = 0; k < 500; k++) {
        const int picture = k < 40 || k % 3 == 0;
        const int cw = 1 + BELOW(picture ? PW : WIDE), ch = 1 + BELOW(picture ? PH : HIGH);
        const int x = BELOW(WIDE + 20) - 20, y = BELOW(HIGH + 5) - 5;
        const int sx = picture ? BELOW(PW - cw + 1) : BELOW(WIDE - cw + 11) - 10, sy = picture ? 0 : BELOW(HIGH - ch + 6) - 5;
        if (picture) {
            bi.h.biHeight = -ch;
            for (int r = 0; r < ch; r++)
                for (int i = 0; i < (int)sizeof from[0]; i++)
                    from[r][i] = (BYTE)BELOW(256);
            SetDIBitsToDevice(dc, x, y, (DWORD)cw, (DWORD)ch, sx, 0, 0, (UINT)ch, from, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        } else
            BitBlt(dc, x, y, cw, ch, dc, sx, sy, SRCCOPY);
        memcpy(was, is, sizeof was);
        for (int r = 0; r < ch; r++)
            for (int i = 0; i < cw; i++)
                if (x + i >= 0 && x + i < WIDE && y + r >= 0 && y + r < HIGH) {
                    if (picture)
                        is[y + r][x + i] = COLOUR_OF(from[r][sx + i]);
                    else if (sx + i >= 0 && sy + r >= 0)
                        is[y + r][x + i] = was[sy + r][sx + i];
                }
        BitBlt(m, 0, 0, WIDE, HIGH, dc, 0, 0, SRCCOPY);
        GdiFlush();
        for (int i = 0; i < WIDE * HIGH; i++) {
            const int c = (now[i * 4] ? 1 : 0) | (now[i * 4 + 1] ? 2 : 0) | (now[i * 4 + 2] ? 4 : 0);
            const int want = is[i / WIDE][i % WIDE];
            if (c != want) {
                char t[120];
                wsprintfA(t, "%s %d, %dx%d from %d,%d to %d,%d: pixel %d,%d is %d, not %d", picture ? "picture" : "copy", k, cw, ch, sx, sy, x, y,
                          i % WIDE, i / WIDE, c, want);
                fail(299, t);
            }
        }
    }
#undef BELOW
#undef COLOUR_OF
    SelectObject(m, old);
    DeleteObject(b);
    DeleteDC(m);
    ReleaseDC(w, dc);
    DestroyWindow(w);
    pump();
}

/* Stretches of many rows, whose rows are made by code that is put together
 * for them, against the same ones drawn a row at a time through a clip region,
 * where loops do it: they come first, as the code is kept. */
void test_stretch_rows(HDC screen)
{
    enum { MW = 97, MH = 41, BYTES = (MW * 4) * MH };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const struct { short sx, sw, sh, dx, dw, dh, mode; } st[] = {
        { 0, 97, 41, 0, 48, 20, COLORONCOLOR }, { 3, 90, 40, 1, 61, 25, COLORONCOLOR }, { 1, 30, 13, 2, 95, 41, COLORONCOLOR },
        { 5, 40, 20, 3, 80, 40, COLORONCOLOR }, { 0, 97, 41, 1, 91, 37, BLACKONWHITE }, { 2, 95, 39, 0, 31, 13, WHITEONBLACK },
        { 2, 80, 41, 90, -53, 41, BLACKONWHITE }, { 0, 50, 41, 96, -97, 41, COLORONCOLOR }, { 0, 97, 41, 5, 4, 9, WHITEONBLACK },
        { 7, 64, 41, 8, 64, 30, BLACKONWHITE }, { 9, 60, 41, 75, -60, 41, COLORONCOLOR },
    };
    HDC src[4], dst[4], all[4];
    BYTE *from[4], *a[4], *b[4];
    char msg[80];
    for (int i = 0; i < 4; i++) {
        HDC *dc[3] = { &src[i], &dst[i], &all[i] };
        BYTE **px[3] = { &from[i], &a[i], &b[i] };
        bi.h.biBitCount = (WORD)(i * 8 + 8);
        for (int k = 0; k < 3; k++) {
            for (int c = 0; c < 256; c++)
                bi.c[c] = k ? (RGBQUAD){ (BYTE)c, (BYTE)c, (BYTE)c, 0 } : (RGBQUAD){ (BYTE)(c * 7), (BYTE)c, (BYTE)(c * 3), 0 };
            *dc[k] = CreateCompatibleDC(screen);
            if (!*dc[k] || !SelectObject(*dc[k], CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)px[k], NULL, 0)))
                fail(290, "stretch setup");
        }
        int pitch = (MW * (i + 1) + 3) & ~3;
        for (int k = 0; k < pitch * MH; k++)
            from[i][k] = i == 3 && (k & 3) == 3 ? 0 : (BYTE)(k * 29 ^ k >> 5 ^ k >> 9);
    }
    for (int f = 0; f < 4; f++)
        for (int t = 0; t < 4; t++)
            for (unsigned n = 0; n < sizeof st / sizeof *st; n++) {
                int pitch = (MW * (t + 1) + 3) & ~3;
                DWORD rop = n % 4 == 3 ? SRCINVERT : SRCCOPY;
                for (int k = 0; k < pitch * MH; k++)
                    a[t][k] = b[t][k] = t == 3 && (k & 3) == 3 ? 0 : (BYTE)(k ^ k >> 3);
                SetStretchBltMode(dst[t], st[n].mode);
                SetStretchBltMode(all[t], st[n].mode);
                for (int y = 0; y < MH; y++) {
                    HRGN row = CreateRectRgn(0, y, MW, y + 1);
                    SelectClipRgn(dst[t], row);
                    DeleteObject(row);
                    StretchBlt(dst[t], st[n].dx, 0, st[n].dw, st[n].dh, src[f], st[n].sx, 0, st[n].sw, st[n].sh, rop);
                }
                SelectClipRgn(dst[t], NULL);
                StretchBlt(all[t], st[n].dx, 0, st[n].dw, st[n].dh, src[f], st[n].sx, 0, st[n].sw, st[n].sh, rop);
                GdiFlush();
                for (int k = 0; k < pitch * MH; k++)
                    if (a[t][k] != b[t][k]) {
                        wsprintfA(msg, "stretch %u from %d to %d bits, byte %d: %x, not %x", n, f * 8 + 8, t * 8 + 8, k, b[t][k], a[t][k]);
                        fail(290, msg);
                    }
            }
    for (int i = 0; i < 4; i++) {
        HDC dc[3] = { src[i], dst[i], all[i] };
        for (int k = 0; k < 3; k++) {
            HBITMAP own = GetCurrentObject(dc[k], OBJ_BITMAP);
            DeleteDC(dc[k]);
            DeleteObject(own);
        }
    }
}

/* Pictures of 8 bits onto 16, 24 and 32, every width up to 70 at every place
 * in a dword, noisy and with runs, against the colours worked out here. Their
 * channels end in three ones: no rounding. */
void test_from8(HDC screen)
{
    enum { MW = 80, MH = 3, ROW = MW * 4 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const DWORD rop[4] = { SRCCOPY, SRCAND, SRCINVERT, SRCPAINT };
    static BYTE want[ROW * MH];
    RGBQUAD table[256];
    HDC src = CreateCompatibleDC(screen), dst[4];
    BYTE *from, *to[4];
    char msg[80];
    for (int c = 0; c < 256; c++)
        table[c] = bi.c[c] = (RGBQUAD){ (BYTE)(c * 5 | 7), (BYTE)(c * 11 | 7), (BYTE)(c * 23 | 7), 0 };
    BOOL ok = src && SelectObject(src, CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&from, NULL, 0));
    for (int i = 0; i < 4; i++) {               /* 555, 565, 24 and 32 bits */
        static const DWORD masks[3] = { 0xF800, 0x7E0, 0x1F };
        bi.h.biBitCount = (WORD)(i < 2 ? 16 : i * 8 + 8);
        bi.h.biCompression = i == 1 ? BI_BITFIELDS : BI_RGB;
        memcpy(bi.c, masks, sizeof masks);
        dst[i] = CreateCompatibleDC(screen);
        ok = ok && dst[i] && SelectObject(dst[i], CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&to[i], NULL, 0));
    }
    if (!ok)
        fail(291, "8-bit picture setup");
    bi.h.biBitCount = 8;
    bi.h.biCompression = BI_RGB;
    memcpy(bi.c, table, sizeof table);
    for (int i = 0; i < 4; i++)
        for (int w = 1; w <= 70; w++)
            for (int k = 0; k < 16; k++) {
                int x = k & 3, sx = k >> 2, bytes = i < 2 ? 2 : i + 1, pitch = (MW * bytes + 3) & ~3, op = w % 5 ? 0 : k & 3;
                GdiFlush();
                for (int n = 0; n < MW * MH; n++)
                    from[n] = w & 1 ? (BYTE)(n * 77 ^ n >> 3) : (BYTE)(n % MW / 37 * 50 + w);
                for (int n = 0; n < pitch * MH; n++)
                    want[n] = to[i][n] = i == 3 && (n & 3) == 3 ? 0 : (BYTE)(n * 13 ^ w);
                for (int y = 0; y < MH; y++)
                    for (int n = 0; n < w; n++) {
                        RGBQUAD c = table[from[y * MW + sx + n]];
                        DWORD v = i == 0 ? (DWORD)(c.rgbRed >> 3 << 10 | c.rgbGreen >> 3 << 5 | c.rgbBlue >> 3) :
                                  i == 1 ? (DWORD)(c.rgbRed >> 3 << 11 | c.rgbGreen >> 2 << 5 | c.rgbBlue >> 3) :
                                           (DWORD)(c.rgbRed << 16 | c.rgbGreen << 8 | c.rgbBlue);
                        for (int b = 0; b < bytes; b++, v >>= 8) {
                            BYTE *q = &want[y * pitch + (x + n) * bytes + b];
                            *q = (BYTE)(op == 0 ? v : op == 1 ? *q & v : op == 2 ? *q ^ v : *q | v);
                        }
                    }
                if (op || k & 1)
                    BitBlt(dst[i], x, 0, w, MH, src, sx, 0, rop[op]);
                else
                    SetDIBitsToDevice(dst[i], x, 0, (DWORD)w, MH, sx, 0, 0, MH, from, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
                GdiFlush();
                for (int n = 0; n < pitch * MH; n++)
                    if (to[i][n] != want[n]) {
                        wsprintfA(msg, "8-bit picture, kind %d, %d wide, case %d, byte %d: %x, not %x", i, w, k, n, to[i][n], want[n]);
                        fail(291, msg);
                    }
            }
    for (int i = 0; i < 5; i++) {
        HDC dc = i < 4 ? dst[i] : src;
        HBITMAP own = GetCurrentObject(dc, OBJ_BITMAP);
        DeleteDC(dc);
        DeleteObject(own);
    }
}

/* Small pictures of 8 bits under raster operations with a brush, again and
 * again so that what is kept from one call to the next is used, against the
 * bits worked out here. The picture's colours, the text colour and the
 * brush's origin change on the way. */
void test_small_mixes(HDC screen)
{
    enum { MW = 64, MH = 24, ROW = MW * 4 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const DWORD rop[8] = { 0x00B8074A, 0x00E20746, SRCAND, SRCERASE, MERGEPAINT, PATPAINT, 0x00960169, NOTSRCCOPY };
    static const DWORD masks[3] = { 0xF800, 0x7E0, 0x1F };
    static const WORD bits[8] = { 0x55, 0xAA, 0x0F, 0xF0, 0x33, 0x81, 0xFE, 0x10 };
    static BYTE want[ROW * MH];
    RGBQUAD table[256];
    HDC src = CreateCompatibleDC(screen);
    HBITMAP mono = CreateBitmap(8, 8, 1, 1, bits);
    BYTE *from, *to;
    char msg[120];
    DWORD seed = 1;
    for (int c = 0; c < 256; c++)
        table[c] = bi.c[c] = (RGBQUAD){ (BYTE)(c * 5 | 7), (BYTE)(c * 11 | 7), (BYTE)(c * 23 | 7), 0 };
    HBITMAP pic = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&from, NULL, 0);
    if (!src || !mono || !pic)
        fail(292, "small picture setup");
    HGDIOBJ src_old = SelectObject(src, pic);
    for (int n = 0; n < MW * MH; n++)
        from[n] = (BYTE)(n * 77 ^ n >> 3);
    for (int i = 0; i < 4; i++) {               /* 555, 565, 24 and 32 bits */
        int bytes = i < 2 ? 2 : i + 1, pitch = MW * bytes;
        bi.h.biBitCount = (WORD)(bytes * 8);
        bi.h.biCompression = i == 1 ? BI_BITFIELDS : BI_RGB;
        memcpy(bi.c, masks, sizeof masks);
        HDC dst = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&to, NULL, 0);
        if (!dst || !bmp)
            fail(292, "small picture setup");
        HGDIOBJ dst_old = SelectObject(dst, bmp);
        for (int n = 0; n < pitch * MH; n++)
            want[n] = to[n] = i == 3 && (n & 3) == 3 ? 0 : (BYTE)(n * 13);
        int ox = 0, oy = 0;
        COLORREF ink[2] = { 0 };                /* of the pattern's bits 0 and 1, or the brush */
        for (int k = 0; k < 16 * 60; k++) {
            int part = k / 60, solid = part & 1, first = k % 30 < 9;    /* large ones first: machine code is made for each row of the brush */
            DWORD code = rop[part >> 1];
            if (k % 30 == 0) {                  /* channels of 0 and 255: every surface has them */
                ox = k / 30 % 8;
                oy = k / 30 % 5;
                ink[0] = RGB(k / 30 & 1 ? 255 : 0, 255, k / 60 & 1 ? 255 : 0);
                ink[1] = RGB(255, 0, k / 30 & 1 ? 0 : 255);
                SetTextColor(dst, ink[0]);
                SetBkColor(dst, ink[1]);
                SetBrushOrgEx(dst, ox, oy, NULL);
                HBRUSH br = solid ? CreateSolidBrush(ink[0]) : CreatePatternBrush(mono);
                DeleteObject(SelectObject(dst, br));
            }
            if (k % 7 == 0) {
                int c = k & 255;
                table[c] = (RGBQUAD){ (BYTE)(k * 3 | 7), (BYTE)(k * 7 | 7), (BYTE)(k | 7), 0 };
                SetDIBColorTable(src, (UINT)c, 1, &table[c]);
            }
            seed = seed * 1103515245u + 12345u;
            int w = first ? MW : 1 + (int)(seed >> 8 & 0xFF) % (k % 5 < 2 ? 5 : k % 5 < 4 ? 20 : 60), h = first ? 16 : 1 + (int)(seed >> 16 & 0xFF) % 16;
            int x = (int)(seed >> 11 & 0xFFF) % (MW + 1 - w), y = (int)(seed >> 20) % (MH + 1 - h), sx = k % (MW + 1 - w), sy = k % (MH + 1 - h);
            for (int r = y; r < y + h; r++)
                for (int n = x; n < x + w; n++) {
                    RGBQUAD c = table[from[(r - y + sy) * MW + n - x + sx]];
                    int one = !solid && bits[(r - oy) & 7] >> (7 - ((n - ox) & 7)) & 1;
                    DWORD v[2] = { (DWORD)(c.rgbRed << 16 | c.rgbGreen << 8 | c.rgbBlue),
                                   (DWORD)(GetRValue(ink[one]) << 16 | GetGValue(ink[one]) << 8 | GetBValue(ink[one])) };
                    if (i < 2)
                        for (int t = 0; t < 2; t++)
                            v[t] = i ? (v[t] >> 8 & 0xF800) | (v[t] >> 5 & 0x7E0) | (v[t] >> 3 & 0x1F) :
                                       (v[t] >> 9 & 0x7C00) | (v[t] >> 6 & 0x3E0) | (v[t] >> 3 & 0x1F);
                    for (int b = 0; b < bytes; b++) {
                        BYTE *q = &want[r * pitch + n * bytes + b];
                        int s = (int)(v[0] >> 8 * b), p = (int)(v[1] >> 8 * b), out = 0;
                        for (int t = 0; t < 8; t++)     /* the operation's bit for each brush, source, surface */
                            if (code >> 16 >> t & 1)
                                out |= (t & 4 ? p : ~p) & (t & 2 ? s : ~s) & (t & 1 ? *q : ~*q);
                        *q = i == 3 && b == 3 ? 0 : (BYTE)out;
                    }
                }
            BitBlt(dst, x, y, w, h, src, sx, sy, code);
            GdiFlush();
            for (int n = 0; n < pitch * MH; n++)
                if (to[n] != want[n]) {
                    wsprintfA(msg, "small picture, kind %d, call %d, %dx%d at %d,%d, byte %d: %x, not %x", i, k, w, h, x, y, n, to[n], want[n]);
                    fail(292, msg);
                }
        }
        DeleteObject(SelectObject(dst, GetStockObject(WHITE_BRUSH)));
        SelectObject(dst, dst_old);
        DeleteDC(dst);
        DeleteObject(bmp);
    }
    SelectObject(src, src_old);
    DeleteDC(src);
    DeleteObject(pic);
    DeleteObject(mono);
}

static int same3(const BYTE *a, const BYTE *b)
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

/* Text, fills and copies on pixels of three bytes have the pixels of the same
 * on four: every place in a dword, wide and narrow characters, cut by a
 * region, with the program's own spacing; then copies between the two. */
void test_text24(HDC screen)
{
    enum { MW = 150, MH = 40, P24 = (MW * 3 + 3) & ~3 };
    static BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 0, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const char text[] = "Wide i.l MmW_g@ 08";
    static const INT dx[18] = { 9, 3, 12, 7, 0, 8, 5, 11, 6, 2, 9, 9, 4, 13, 7, 6, 8, 1 };
    static const struct { int h, weight; const char *name; } fonts[4] = {
        { -11, 400, "MS Sans Serif" }, { -13, 700, "Arial" }, { 15, 400, "Fixedsys" }, { -30, 400, "Times New Roman" } };
    HDC dc[2];
    BYTE *px[2];
    char msg[80];
    for (int i = 0; i < 2; i++) {
        bi.bmiHeader.biBitCount = (WORD)(24 + 8 * i);
        dc[i] = CreateCompatibleDC(screen);
        if (!dc[i] || !SelectObject(dc[i], CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&px[i], NULL, 0)))
            fail(293, "24-bit text setup");
    }
    for (int k = 0; k < 4 * 32; k++) {
        HFONT f = CreateFontA(fonts[k & 3].h, 0, 0, 0, fonts[k & 3].weight, 0, 0, 0, 0, 0, 0, 0, 0, fonts[k & 3].name);
        HRGN r = CreateRectRgn(k * 7 % 40, k % 9, 60 + k * 5 % 90, 20 + k % 20);
        COLORREF ink = k & 4 ? RGB(k * 3, 200 - k, 77 + k) : k & 8 ? 0xFFFFFF : 0, back = k & 8 ? RGB(k, 9, k * 2) : RGB(192, 192, 192);
        for (int i = 0; i < 2; i++) {
            RECT whole = { 0, 0, MW, MH }, part = { k % 5, 0, MW - k % 7, MH };
            HBRUSH b = CreateSolidBrush(RGB(k * 2, 255 - k, k));
            HGDIOBJ old = SelectObject(dc[i], f);
            FillRect(dc[i], &whole, GetStockObject(WHITE_BRUSH));
            FillRect(dc[i], &part, b);
            DeleteObject(b);
            SetTextColor(dc[i], ink);
            SetBkColor(dc[i], back);
            SetBkMode(dc[i], k & 16 ? OPAQUE : TRANSPARENT);
            SelectClipRgn(dc[i], k & 32 ? r : NULL);
            ExtTextOutA(dc[i], k / 4 % 13 - 4, k % 11 - 2, 0, NULL, text, 18, k & 64 ? dx : NULL);
            SelectClipRgn(dc[i], NULL);
            SelectObject(dc[i], old);
        }
        DeleteObject(r);
        DeleteObject(f);
        GdiFlush();
        for (int y = 0; y < MH; y++)
            for (int x = 0; x < MW; x++)
                if (!same3(px[0] + y * P24 + x * 3, px[1] + (y * MW + x) * 4) || px[1][(y * MW + x) * 4 + 3]) {
                    wsprintfA(msg, "24-bit text, case %d: (%d,%d) differs", k, x, y);
                    fail(293, msg);
                }
        int to = k & 1, w = 1 + k, x = k / 2 % 5, sx = k / 8 % 5;     /* and a copy to the other one */
        if (w > MW - 5)
            w = MW - 5;
        BitBlt(dc[to], x, 0, w, 8, dc[!to], sx, 20, SRCCOPY);
        GdiFlush();
        for (int y = 0; y < 8; y++)
            for (int n = 0; n < w; n++) {
                BYTE *a = to ? px[1] + (y * MW + x + n) * 4 : px[0] + y * P24 + (x + n) * 3;
                BYTE *b = to ? px[0] + (y + 20) * P24 + (sx + n) * 3 : px[1] + ((y + 20) * MW + sx + n) * 4;
                if (!same3(a, b) || (to && a[3])) {
                    wsprintfA(msg, "24 and 32 bits, case %d: copied pixel (%d,%d) differs", k, n, y);
                    fail(293, msg);
                }
            }
    }
    for (int i = 0; i < 2; i++) {
        HBITMAP own = GetCurrentObject(dc[i], OBJ_BITMAP);
        DeleteDC(dc[i]);
        DeleteObject(own);
    }
}

/* a channel of so many bits as BitBlt widens it: its lowest bit again and again */
static DWORD widened(DWORD v, int bits)
{
    return v << (8 - bits) | (v & 1 ? (1u << (8 - bits)) - 1 : 0);
}

/* Copies between 16 bits, both formats, and 32, plain, with a raster
 * operation and through a region, have the pixels worked out one by one:
 * with the spare bit of RGB555, which is bit 24 at 32 bits. A stretched
 * copy has the colours of one to 24 bits. */
void test_rows16(HDC screen)
{
    enum { MW = 256, MH = 64, SW = 99, SH = 41 };
    static struct { BITMAPINFOHEADER h; DWORD mask[3]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 0, BI_BITFIELDS, 0, 0, 0, 0, 0 }, { 0 } };
    static const DWORD rops[3] = { SRCCOPY, SRCINVERT, SRCERASE };
    char msg[100];
    HDC dc[4];                          /* 555, 565, 32 bits, 24 bits */
    WORD *in[2];
    BYTE *small;
    DWORD *px;
    for (int six = 0; six < 2; six++) {
        for (int i = 0; i < 4; i++) {
            int deep = i >= 2;
            void *bits;
            bi.h.biBitCount = (WORD)(i == 2 ? 32 : deep ? 24 : 16);
            bi.h.biCompression = i == 3 ? BI_RGB : BI_BITFIELDS;
            bi.mask[0] = deep ? 0xFF0000 : i ? 0xF800 : 0x7C00;
            bi.mask[1] = deep ? 0xFF00 : i ? 0x7E0 : 0x3E0;
            bi.mask[2] = deep ? 0xFF : 31;
            dc[i] = CreateCompatibleDC(screen);
            if (!dc[i] || !SelectObject(dc[i], CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0)))
                fail(294, "16-bit rows setup");
            if (i == 2) px = bits; else if (deep) small = bits; else in[i] = bits;
        }
        HRGN hole = CreateRectRgn(0, 0, MW, MH), cut = CreateRectRgn(31, 5, 60, 50);
        CombineRgn(hole, hole, cut, RGN_DIFF);
        for (int k = 0; k < 4 * 3 * 2; k++) {
            int x0 = k & 3, w = MW - 3 - k % 5, op = k / 4 % 3, clip = k >= 12;
            for (int i = 0; i < MW * MH; i++) {     /* every value of 16 bits in four rounds */
                in[six][i] = (WORD)((i * 4 + (k & 3)) * 0x6255u + 1);
                px[i] = (DWORD)i * 0x9E3779B1u;
            }
            SelectClipRgn(dc[2], clip ? hole : NULL);
            BitBlt(dc[2], x0, 0, w, MH, dc[six], 1, 0, rops[op]);
            GdiFlush();
            for (int i = 0; i < MW * MH; i++) {
                int x = i % MW, y = i / MW, n = x - x0;
                DWORD was = (DWORD)i * 0x9E3779B1u, want = was;
                if (n >= 0 && n < w && !(clip && x >= 31 && x < 60 && y >= 5 && y < 50)) {
                    DWORD v = in[six][y * MW + n + 1];
                    v = six ? widened(v >> 11, 5) << 16 | widened(v >> 5 & 63, 6) << 8 | widened(v & 31, 5)
                            : (v >> 15) << 24 | widened(v >> 10 & 31, 5) << 16 | widened(v >> 5 & 31, 5) << 8 | widened(v & 31, 5);
                    want = op == 0 ? v : op == 1 ? was ^ v : v & ~was;
                }
                if (px[i] != want) {
                    wsprintfA(msg, "16 to 32 bits, %d, case %d: (%d,%d) is %08lX, not %08lX", 555 + 10 * six, k, x, y, px[i], want);
                    fail(294, msg);
                }
            }
            for (int i = 0; i < MW * MH; i++) {
                px[i] = (DWORD)i * 0x9E3779B1u;
                in[six][i] = (WORD)(i * 7);
            }
            SelectClipRgn(dc[six], clip ? hole : NULL);
            BitBlt(dc[six], x0, 0, w, MH, dc[2], 1, 0, rops[op]);
            GdiFlush();
            for (int i = 0; i < MW * MH; i++) {
                int x = i % MW, y = i / MW, n = x - x0;
                WORD was = (WORD)(i * 7), want = was;
                if (n >= 0 && n < w && !(clip && x >= 31 && x < 60 && y >= 5 && y < 50)) {
                    DWORD p = px[y * MW + n + 1];
                    WORD v = six ? (WORD)((p >> 8 & 0xF800) | (p >> 5 & 0x7E0) | (p >> 3 & 31))
                                 : (WORD)((p >> 9 & 0xFC00) | (p >> 6 & 0x3E0) | (p >> 3 & 31));
                    want = op == 0 ? v : op == 1 ? was ^ v : v & (WORD)~was;
                }
                if (in[six][i] != want) {
                    wsprintfA(msg, "32 to 16 bits, %d, case %d: (%d,%d) is %04X, not %04X", 555 + 10 * six, k, x, y, in[six][i], want);
                    fail(294, msg);
                }
            }
            SelectClipRgn(dc[six], NULL);
        }
        SelectClipRgn(dc[2], NULL);
        for (int k = 0; k < 8; k++) {   /* larger, smaller, mirrored, with pixels joined */
            int w = k & 1 ? SW : MW, h = k & 1 ? SH : MH, sw = k & 1 ? MW : SW, sh = k & 1 ? MH : SH, mode = k & 2 ? BLACKONWHITE : COLORONCOLOR;
            for (int i = 0; i < 2; i++) {
                SetStretchBltMode(dc[2 + i], mode);
                PatBlt(dc[2 + i], 0, 0, MW, MH, BLACKNESS);
                StretchBlt(dc[2 + i], k & 4 ? w - 1 : 0, 0, k & 4 ? -w : w, h, dc[six], 0, 0, sw, sh, SRCCOPY);
            }
            GdiFlush();
            for (int i = 0; i < MW * MH; i++) {
                DWORD want = small[i * 3] | (DWORD)small[i * 3 + 1] << 8 | (DWORD)small[i * 3 + 2] << 16;
                if (i % MW >= w || i / MW >= h)
                    want = 0;
                else if (i)             /* the fourth byte: green or red of the pixel before */
                    want |= (px[i % MW ? i - 1 : i - MW + w - 1] << (i % MW & 1 ? 8 : 16)) & 0xFF000000;
                if (px[i] != want) {
                    wsprintfA(msg, "16 bits stretched to 32, %d, case %d: (%d,%d) is %08lX, not %08lX", 555 + 10 * six, k, i % MW, i / MW, px[i], want);
                    fail(294, msg);
                }
            }
        }
        DeleteObject(hole);
        DeleteObject(cut);
        for (int i = 0; i < 4; i++) {
            HBITMAP own = GetCurrentObject(dc[i], OBJ_BITMAP);
            DeleteDC(dc[i]);
            DeleteObject(own);
        }
    }
}

/* The rows that SetDIBitsToDevice and SetDIBits take of a DIB and where they
 * go, measured on Windows 98 SE (docs/cleanroom/dib-rows.md). A letter is a
 * row of memory, counted from the bits given, a point a row left alone. */
void test_dib_rows(HDC screen)
{
    enum { W = 4, H = 8, HIGH = 12 };
    static const struct { int down, y, sy, cy, start, lines, n; const char *rows; } dev[] = {
        { 0, 2, 0, 8, 0, 8, 8, "..hgfedcba.." }, { 1, 2, 0, 8, 0, 8, 8, "..abcdefgh.." },
        { 0, 2, 5, 2, 0, 8, 2, "..gf........" }, { 1, 2, 5, 2, 0, 8, 2, "..bc........" },   /* a part */
        { 0, 2, 0, 8, 0, 3, 3, "..cba......." }, { 1, 2, 0, 8, 0, 3, 3, "..fgh......." },   /* the first lines */
        { 0, 2, 0, 8, 3, 2, 2, ".....ba....." }, { 1, 2, 0, 8, 3, 2, 2, ".....gh....." },   /* a band */
        { 0, 2, 3, 5, 2, 4, 3, "..dcb......." }, { 1, 2, 3, 5, 2, 4, 3, "..efg......." },   /* a part that begins in a band */
        { 0, 4, 1, 4, 2, 6, 4, "......dcba.." }, { 1, 4, 1, 4, 2, 6, 4, "......efgh.." },   /* and before one: Y is the whole DIB's */
        { 0, 2, -2, 5, 0, 8, 5, "..cba......." }, { 1, 2, -2, 5, 0, 8, 5, "..fgh......." },  /* from below */
        { 0, 2, 6, 5, 0, 8, 2, "..hg........" }, { 1, 2, 6, 5, 0, 8, 2, "..ab........" },   /* over the top */
        { 0, 2, 5, 2, 0, 3, -2, "............" }, { 1, 2, 5, 2, 0, 3, -2, "............" }, /* no such lines */
    };
    static const struct { int down, w, h, start, lines, n; const char *rows; } set[] = {
        { 0, W, H, 0, 8, 8, "hgfedcba...." }, { 1, W, H, 0, 8, 8, "abcdefgh...." },
        { 0, W, H, 0, 3, 3, ".....cba...." }, { 1, W, H, 0, 3, 3, ".....abc...." },
        { 0, W, H, 2, 4, 4, "..dcba......" }, { 1, W, H, 2, 4, 4, "..abcd......" },
        { 0, W, H, 6, 9, 2, "ba.........." }, { 1, W, H, 6, 9, 2, "ab.........." },
        { 0, W, HIGH, 0, 3, 3, ".....cba...." }, { 1, W, HIGH, 0, 3, 3, ".....abc...." },
        { 0, W, H - 1, 0, 8, 0, "............" }, { 1, W, H - 1, 0, 3, 0, "............" },   /* lower than the DIB */
        { 0, W + 1, H, 0, 8, 0, "............" }, { 1, W - 1, H, 0, 8, 0, "............" },   /* of another width */
    };
    static DWORD from[H * 2][W];
    static BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    char got[HIGH + 1], msg[120];
    for (int i = 0; i < H * 2 * W; i++)
        from[i / W][i % W] = (DWORD)(1 + i / W);
    HDC dc = CreateCompatibleDC(screen);
    int devs = sizeof dev / sizeof *dev;
    for (int i = 0; i < devs + (int)(sizeof set / sizeof *set); i++) {
        BITMAPINFO to = bi;
        DWORD *px = NULL;
        int k = i - devs, w = k < 0 ? W : set[k].w, h = k < 0 ? HIGH : set[k].h, n;
        to.bmiHeader.biWidth = w;
        to.bmiHeader.biHeight = -h;
        HBITMAP b = CreateDIBSection(screen, &to, DIB_RGB_COLORS, (void **)&px, NULL, 0);
        if (!b || !px) {
            fail(297, "a bitmap for a DIB's rows");
            break;
        }
        for (int p = 0; p < w * h; p++) px[p] = 0;      /* Windows 98 leaves old memory there */
        bi.bmiHeader.biHeight = (k < 0 ? dev[i].down : set[k].down) ? -H : H;
        if (k < 0) {
            HGDIOBJ old = SelectObject(dc, b);
            n = SetDIBitsToDevice(dc, 0, dev[i].y, W, (DWORD)dev[i].cy, 0, dev[i].sy, (UINT)dev[i].start, (UINT)dev[i].lines,
                                  from, &bi, DIB_RGB_COLORS);
            GdiFlush();
            SelectObject(dc, old);
        } else
            n = SetDIBits(screen, b, (UINT)set[k].start, (UINT)set[k].lines, from, &bi, DIB_RGB_COLORS);
        for (int y = 0; y < HIGH; y++)
            got[y] = y < h && px[y * w] ? (char)('a' - 1 + (px[y * w] & 31)) : '.';
        got[HIGH] = 0;
        if (n != (k < 0 ? dev[i].n : set[k].n) || lstrcmpA(got, k < 0 ? dev[i].rows : set[k].rows)) {
            wsprintfA(msg, "%s, case %d: answer %d, rows %s", k < 0 ? "SetDIBitsToDevice" : "SetDIBits", k < 0 ? i : k, n, got);
            fail(297, msg);
        }
        DeleteObject(b);
    }
    /* what is recorded in a metafile is what is drawn */
    for (int i = 0; i < devs; i++) {
        BITMAPINFO to = bi;
        DWORD *px = NULL;
        to.bmiHeader.biHeight = -HIGH;
        HBITMAP b = CreateDIBSection(screen, &to, DIB_RGB_COLORS, (void **)&px, NULL, 0);
        for (int p = 0; px && p < W * HIGH; p++) px[p] = 0;
        HDC rec = CreateMetaFileA(NULL);
        bi.bmiHeader.biHeight = dev[i].down ? -H : H;
        SetDIBitsToDevice(rec, 0, dev[i].y, W, (DWORD)dev[i].cy, 0, dev[i].sy, (UINT)dev[i].start, (UINT)dev[i].lines, from, &bi, DIB_RGB_COLORS);
        HMETAFILE m = CloseMetaFile(rec);
        HGDIOBJ old = SelectObject(dc, b);
        PlayMetaFile(dc, m);
        GdiFlush();
        SelectObject(dc, old);
        for (int y = 0; px && y < HIGH; y++)
            got[y] = px[y * W] ? (char)('a' - 1 + (px[y * W] & 31)) : '.';
        if (lstrcmpA(got, dev[i].rows)) {
            wsprintfA(msg, "SetDIBitsToDevice in a metafile, case %d: rows %s", i, got);
            fail(297, msg);
        }
        DeleteMetaFile(m);
        DeleteObject(b);
    }
    DeleteDC(dc);
}

/* Rectangles under brushes that repeat after 8 pixels: each has the pixels
 * that the brush has at that place, whatever was drawn just before. Two
 * brushes take turns, and are replaced, moved and given other colours. */
void test_brush_fills(HDC screen)
{
    enum { MW = 48, MH = 24 };
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof(BITMAPINFOHEADER), MW, -MH, 1, 8, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const BYTE depth[4] = { 8, 16, 24, 32 };
    static const COLORREF full[8] = { 0, 0xFF, 0xFF00, 0xFFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF };  /* every surface has them */
    static COLORREF want[MW * MH], tile[2][64];
    char msg[120];
    DWORD seed = 7, *seen = NULL;
    HDC eye = CreateCompatibleDC(screen);       /* a copy of 32 bits, to be read */
    bi.h.biBitCount = 32;
    HBITMAP copy = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&seen, NULL, 0);
    HGDIOBJ eye_old = SelectObject(eye, copy);
    if (!copy)
        fail(298, "brush fill setup");
    for (int i = 0; i < 8; i++)
        bi.c[i] = (RGBQUAD){ GetBValue(full[i]), GetGValue(full[i]), GetRValue(full[i]), 0 };
    for (int i = 0; i < 4; i++) {
        void *px = NULL;
        bi.h.biBitCount = depth[i];
        HDC dst = CreateCompatibleDC(screen), one = CreateCompatibleDC(dst);
        HBITMAP bmp = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &px, NULL, 0), back = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &px, NULL, 0);
        if (!dst || !one || !bmp || !back) {
            fail(298, "brush fill setup");
            break;
        }
        HGDIOBJ dst_old = SelectObject(dst, bmp), one_old = SelectObject(one, back);
        PatBlt(dst, 0, 0, MW, MH, BLACKNESS);
        memset(want, 0, sizeof want);
        HBRUSH br[2] = { NULL, NULL };
        int mono[2] = { 0 }, ox = 0, oy = 0;
        COLORREF ink[2] = { 0, 0xFFFFFF };      /* the text and background colours */
        for (int k = 0; k < 400; k++) {
            int b = k & 1;
            seed = seed * 1103515245u + 12345u;
            if (k % 40 < 2) {
                WORD bits[8];
                mono[b] = (k / 40 + b) & 1;
                for (int t = 0; t < 64; t++) {
                    seed = seed * 1103515245u + 12345u;
                    tile[b][t] = full[mono[b] ? seed >> 16 & 1 : seed >> 16 & 7];
                    if (!(t & 7))
                        bits[t >> 3] = 0;
                    if (mono[b])
                        bits[t >> 3] |= (WORD)((seed >> 16 & 1) << (7 - (t & 7)));
                    else
                        SetPixel(one, t & 7, t >> 3, tile[b][t]);
                }
                HBITMAP m = mono[b] ? CreateBitmap(8, 8, 1, 1, bits) : CreateCompatibleBitmap(one, 8, 8);
                if (!mono[b]) {
                    HDC t = CreateCompatibleDC(one);
                    HGDIOBJ old = SelectObject(t, m);
                    BitBlt(t, 0, 0, 8, 8, one, 0, 0, SRCCOPY);
                    SelectObject(t, old);
                    DeleteDC(t);
                }
                if (br[b])
                    DeleteObject(br[b]);
                br[b] = CreatePatternBrush(m);
                DeleteObject(m);
            }
            if (k % 14 == 9) {
                ink[0] = full[seed >> 16 & 7];
                ink[1] = full[seed >> 20 & 7];
                SetTextColor(dst, ink[0]);
                SetBkColor(dst, ink[1]);
            }
            if (k % 22 == 13) {
                ox = (int)(seed >> 16 & 7);
                oy = (int)(seed >> 20 & 7);
                SetBrushOrgEx(dst, ox, oy, NULL);
            }
            int w = 1 + (int)(seed >> 8 & 0xFF) % (k % 3 ? 10 : MW), h = 1 + (int)(seed >> 16 & 0xFF) % MH;
            int x = (int)(seed >> 11 & 0xFFF) % (MW + 1 - w), y = (int)(seed >> 20) % (MH + 1 - h), flips = k % 5 == 4;
            for (int r = y; r < y + h; r++)
                for (int n = x; n < x + w; n++) {
                    COLORREF p = tile[b][((r - oy) & 7) * 8 + ((n - ox) & 7)];
                    if (mono[b])
                        p = ink[p != 0];
                    want[r * MW + n] = flips ? want[r * MW + n] ^ p : p;
                }
            HGDIOBJ old = SelectObject(dst, br[b]);
            PatBlt(dst, x, y, w, h, flips && depth[i] > 8 ? PATINVERT : PATCOPY);
            SelectObject(dst, old);
            if (flips && depth[i] == 8)         /* it flips the numbers of colours there: bring back what is counted here */
                for (int r = y; r < y + h; r++)
                    for (int n = x; n < x + w; n++)
                        SetPixel(dst, n, r, want[r * MW + n]);
            BitBlt(eye, 0, 0, MW, MH, dst, 0, 0, SRCCOPY);
            GdiFlush();
            for (int n = 0; n < MW * MH; n++) {
                COLORREF got = RGB(seen[n] >> 16, seen[n] >> 8, seen[n]);
                if (got != want[n]) {
                    wsprintfA(msg, "brush fill, %d bits, call %d, %dx%d at %d,%d: (%d,%d) is %06lX, not %06lX", depth[i], k, w, h, x, y, n % MW, n / MW, got, want[n]);
                    fail(298, msg);
                }
            }
        }
        DeleteObject(br[0]);
        DeleteObject(br[1]);
        SelectObject(dst, dst_old);
        SelectObject(one, one_old);
        DeleteDC(dst);
        DeleteDC(one);
        DeleteObject(bmp);
        DeleteObject(back);
    }
    SelectObject(eye, eye_old);
    DeleteDC(eye);
    DeleteObject(copy);
}
