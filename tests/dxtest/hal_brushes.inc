/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* What GDI gives a display driver to fill (w32/gdi32/drv.c) looks as in
 * a bitmap in memory, where GDI draws alone: the raster operations without a
 * source under plain, dithered, patterned and hatched brushes, at odd
 * places, with a brush origin and through a clip region. W16DISP.DRV
 * passes the first ones of a kind to the DIB engine, GDI does the others.
 * Stretched pictures too, which never go to the driver, and lines. */
#define BR_W 200
#define BR_H 120
static DWORD brush_bits[2][BR_W * BR_H];
static void brush_scene(HDC dc, int step, HBRUSH br, DWORD rop, HDC tile)
{
    PatBlt(dc, 0, 0, BR_W, BR_H, WHITENESS);
    BitBlt(dc, 20, 10, 64, 48, tile, 0, 0, SRCCOPY);
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchBlt(dc, 90, 5, 101 - step % 7, 77 + step % 5, tile, step % 3, 1, 50, 40, step & 1 ? SRCCOPY : SRCINVERT);
    HRGN r = CreateRectRgn(3, 3, 120, 110), r2 = CreateRectRgn(40, 50, 77, 61);
    CombineRgn(r, r, r2, RGN_DIFF);
    SelectClipRgn(dc, step & 2 ? r : NULL);
    SetBrushOrgEx(dc, step % 11, step % 5, NULL);
    SetTextColor(dc, RGB(128, 0, 0));
    SetBkColor(dc, RGB(0, 255, 255));
    HGDIOBJ old = SelectObject(dc, br);
    PatBlt(dc, 5 + step % 8, 7, 150, 90, rop);
    PatBlt(dc, 160, 20, 7, 60, rop);
    PatBlt(dc, 2, 100, 190, 3, rop);
    SelectObject(dc, old);
    SelectClipRgn(dc, NULL);
    SetBrushOrgEx(dc, 0, 0, NULL);
    DeleteObject(r);
    DeleteObject(r2);
}
/* Lines between fills, which leave the chip busy: W16DISP.DRV passes them
 * to the DIB engine, which refuses, so GDI draws every one. S3MM.DRV has
 * the chip draw them, which also draws the end of a level line to the
 * left (docs/cleanroom/win16-display.md). */
static void line_scene(HDC dc, int step)
{
    static const int rops[] = { R2_COPYPEN, R2_XORPEN, R2_NOT, R2_MERGEPEN };
    HRGN r = CreateRectRgn(3, 3, 120, 110), r2 = CreateRectRgn(40, 50, 77, 61);
    HPEN pen = CreatePen(step % 5 == 4 ? PS_DASH : PS_SOLID, step % 7 == 6 ? 3 : 1, RGB(0, 0, 128));
    HGDIOBJ old = SelectObject(dc, pen);
    PatBlt(dc, 0, 0, BR_W, BR_H, WHITENESS);
    CombineRgn(r, r, r2, RGN_DIFF);
    SelectClipRgn(dc, step & 2 ? r : NULL);
    SetROP2(dc, rops[step % 4]);
    SetBkColor(dc, RGB(0, 255, 255));
    for (int i = 0; i < 12; i++) {
        POINT p[4] = { { i * 17, step }, { 190 - i * 9, 5 + i * 9 }, { 190 - i * 9, 100 }, { step * 3, 110 - i * 5 } };
        PatBlt(dc, i * 14, i * 8, 60, 20, i & 1 ? DSTINVERT : BLACKNESS);
        MoveToEx(dc, i * 16, 0, NULL);
        LineTo(dc, BR_W - 1 - i * 16, BR_H - 1);
        Polyline(dc, p, 4);
    }
    SetROP2(dc, R2_COPYPEN);
    SelectClipRgn(dc, NULL);
    DeleteObject(SelectObject(dc, old));
    DeleteObject(r);
    DeleteObject(r2);
}
/* Pictures from memory with every operation of the source and the screen:
 * twice from a bitmap that has not changed, so that the second one can come
 * from a copy in video memory, after it was drawn on, through a clip
 * region, past the bitmap's edges, and once from a DIB section. */
static const DWORD src_rops[] = { SRCCOPY, SRCAND, SRCPAINT, SRCINVERT, NOTSRCCOPY, SRCERASE, NOTSRCERASE, MERGEPAINT,
                                  0x00220326, 0x007700E6, 0x00990066, 0x00DD0228 };
static void bitmap_scene(HDC dc, int step, HDC tile, HDC dib, HBRUSH ground)
{
    DWORD rop = src_rops[step % 12];
    HRGN r = CreateRectRgn(3, 3, 120, 110), r2 = CreateRectRgn(40, 50, 77, 61);
    CombineRgn(r, r, r2, RGN_DIFF);
    HGDIOBJ old = SelectObject(dc, ground);
    PatBlt(dc, 0, 0, BR_W, BR_H, PATCOPY);
    SelectObject(dc, old);
    PatBlt(tile, 0, 0, 64, 48, WHITENESS);
    for (int i = 0; i < 3; i++) {
        PatBlt(tile, 3 + step % 9 + i * 16, 5 + i * 9, 20, 12, i & 1 ? DSTINVERT : BLACKNESS);
        SelectClipRgn(dc, i == 1 ? r : NULL);
        BitBlt(dc, 1 + i * 60, 2 + i, 64, 48, tile, 0, 0, rop);
        BitBlt(dc, 5 + i * 50, 40 + step % 5, 50, 40, tile, 7, 3, rop);
        BitBlt(dc, 120 - i * 40, 85, 70, 30, tile, -4, 30, rop);
        BitBlt(dc, 30 + i * 3, 60, 40, 32, dib, step % 5, 1, rop);
    }
    SelectClipRgn(dc, NULL);
    DeleteObject(r);
    DeleteObject(r2);
}
static void t_driver_brushes(void)
{
    static const DWORD rops[] = { PATCOPY, 0x000500A9, 0x000A0329, 0x000F0001, 0x00500325, DSTINVERT, PATINVERT, 0x005F00E9,
                                  0x00A000C9, 0x00A50065, 0x00AA0029, 0x00AF0229, 0x00F50225, 0x00FA0089, BLACKNESS, WHITENESS };
    static const WORD rows[8] = { 0x81, 0x42, 0x24, 0x18, 0x3C, 0x24, 0x42, 0x81 };
    HDC dc = GetDC(NULL), mem[2] = { CreateCompatibleDC(dc), CreateCompatibleDC(dc) }, tile = CreateCompatibleDC(dc);
    HBITMAP bm[2] = { CreateCompatibleBitmap(dc, BR_W, BR_H), CreateCompatibleBitmap(dc, BR_W, BR_H) };
    HBITMAP tb = CreateCompatibleBitmap(dc, 64, 48), mono = CreateBitmap(8, 8, 1, 1, rows);
    HGDIOBJ o0 = SelectObject(mem[0], bm[0]), o1 = SelectObject(mem[1], bm[1]), ot = SelectObject(tile, tb);
    for (int i = 0; i < 48; i++) {
        RECT r = { i % 8 * 8, i / 8 * 8, i % 8 * 8 + 5 + i % 4, i / 8 * 8 + 8 };
        HBRUSH b = CreateSolidBrush(PALETTEINDEX(i % 10));
        FillRect(tile, &r, b);
        DeleteObject(b);
    }
    HBRUSH br[5] = { CreateSolidBrush(RGB(0, 0, 128)), CreateSolidBrush(RGB(90, 170, 40)), CreatePatternBrush(mono),
                     CreatePatternBrush(tb), CreateHatchBrush(HS_DIAGCROSS, RGB(255, 0, 0)) };
    int n = 0, bad = 0;
    for (int again = 0; again < 3; again++)
        for (int b = 0; b < 5; b++)
            for (int k = 0; k < 16; k++, n++) {
                BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), BR_W, -BR_H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
                brush_scene(dc, n, br[b], rops[k], tile);
                BitBlt(mem[0], 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
                brush_scene(mem[1], n, br[b], rops[k], tile);
                for (int i = 0; i < 2; i++)
                    GetDIBits(dc, bm[i], 0, BR_H, brush_bits[i], &bi, DIB_RGB_COLORS);
                int at = 0;
                while (at < BR_W * BR_H && brush_bits[0][at] == brush_bits[1][at])
                    at++;
                if (at < BR_W * BR_H && !bad++)
                    note("brush %d, rop %x: pixel %d,%d is %x on the screen, %x in memory", b, (unsigned)rops[k], at % BR_W,
                         at / BR_W, (unsigned)brush_bits[0][at], (unsigned)brush_bits[1][at]);
            }
    CHECK(!bad, "%d of %d fills on the driver's screen differ from memory", bad, n);
    bad = 0;
    for (int k = 0; k < 40; k++) {
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), BR_W, -BR_H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
        line_scene(dc, k);
        BitBlt(mem[0], 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
        line_scene(mem[1], k);
        for (int i = 0; i < 2; i++)
            GetDIBits(dc, bm[i], 0, BR_H, brush_bits[i], &bi, DIB_RGB_COLORS);
        int at = -1, diff = 0;
        DWORD sum = 0;
        for (int i = 0; i < BR_W * BR_H; i++) {
            sum = (sum << 5 | sum >> 27) ^ (brush_bits[0][i] & 0xF8F8F8);
            if (brush_bits[0][i] != brush_bits[1][i] && !diff++)
                at = i;
        }
        if (fills_only)
            note("lines, picture %d: %x on the screen, %d pixels differ from memory", k, (unsigned)sum, diff);
        if (diff && !bad++)
            note("lines, picture %d: pixel %d,%d is %x on the screen, %x in memory", k, at % BR_W, at / BR_W,
                 (unsigned)brush_bits[0][at], (unsigned)brush_bits[1][at]);
    }
    BITMAPINFO di = { { sizeof(BITMAPINFOHEADER), 48, 36, 1, 24, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    BYTE *db;
    HDC dib = CreateCompatibleDC(dc);
    HBITMAP ds = CreateDIBSection(dc, &di, DIB_RGB_COLORS, (void **)&db, NULL, 0);
    HGDIOBJ od = SelectObject(dib, ds);
    for (int i = 0; ds && i < 48 * 36 * 3; i++)
        db[i] = (i / 3 % 48 / 6 + i / 144 / 5) >> i % 3 & 1 ? 255 : 0;
    int late = 0;
    for (int k = 0; k < 48; k++) {
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), BR_W, -BR_H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
        bitmap_scene(dc, k, tile, dib, br[k % 5]);
        BitBlt(mem[0], 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
        bitmap_scene(mem[1], k, tile, dib, br[k % 5]);
        for (int i = 0; i < 2; i++)
            GetDIBits(dc, bm[i], 0, BR_H, brush_bits[i], &bi, DIB_RGB_COLORS);
        int at = 0;
        while (at < BR_W * BR_H && brush_bits[0][at] == brush_bits[1][at])
            at++;
        if (at < BR_W * BR_H && !late++)
            note("rop %x: pixel %d,%d is %x on the screen, %x in memory", (unsigned)src_rops[k % 12], at % BR_W, at / BR_W,
                 (unsigned)brush_bits[0][at], (unsigned)brush_bits[1][at]);
    }
    CHECK(ds && !late, "%d of 48 pictures from memory on the driver's screen differ", late);
    SelectObject(dib, od);
    DeleteObject(ds);
    DeleteDC(dib);
    /* The chip draws lines when a level line to the left has its end (S3)
     * or a half is rounded the other way than GDI does (3dfx, S3). */
    HDC own = GetDC(NULL);
    PatBlt(own, 0, 0, 8, 8, WHITENESS);
    MoveToEx(own, 6, 2, NULL);
    LineTo(own, 1, 2);
    int engine = GetPixel(own, 1, 2) == 0;
    static const POINT ends[] = { { 2, 1 }, { 2, -1 }, { -2, 1 }, { -2, -1 }, { 1, 2 }, { 1, -2 }, { -1, 2 }, { -1, -2 } };
    for (int k = 0; k < 8; k++) {
        HDC on[2] = { own, mem[1] };
        COLORREF at[2];
        for (int i = 0; i < 2; i++) {
            PatBlt(on[i], 0, 0, 8, 8, WHITENESS);
            MoveToEx(on[i], 4, 4, NULL);
            LineTo(on[i], 4 + ends[k].x, 4 + ends[k].y);
            at[i] = GetPixel(on[i], 4 + ends[k].x / 2, 4 + ends[k].y / 2);
        }
        engine |= at[0] != at[1];
        if (fills_only)
            note("line to %d,%d: a half is %x on the screen, %x in memory", (int)ends[k].x, (int)ends[k].y, (unsigned)at[0],
                 (unsigned)at[1]);
    }
    ReleaseDC(NULL, own);
    if (engine)
        note("the chip draws lines: %d of 40 pictures differ from memory", bad);
    else
        CHECK(!bad, "%d of 40 pictures of lines on the driver's screen differ from memory", bad);
    note("fills on the driver's screen: %d, %d bits a pixel", n, GetDeviceCaps(dc, BITSPIXEL));
    for (int i = 0; i < 5; i++)
        DeleteObject(br[i]);
    SelectObject(mem[0], o0);
    SelectObject(mem[1], o1);
    SelectObject(tile, ot);
    DeleteObject(bm[0]);
    DeleteObject(bm[1]);
    DeleteObject(tb);
    DeleteObject(mono);
    DeleteDC(mem[0]);
    DeleteDC(mem[1]);
    DeleteDC(tile);
    ReleaseDC(NULL, dc);
    InvalidateRect(NULL, NULL, TRUE);
}
