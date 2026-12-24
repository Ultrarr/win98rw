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
    /* Whoever draws, a line has the pen's colour from its first point on,
     * also when it leaves the screen: MGA.DRV's pens are not the engine's. */
    static const POINT away[] = { { 5, 1 }, { 1, 5 }, { 1, 1 }, { 7, 5 }, { 5, 7 }, { 5, -20 }, { -20, 5 } };
    static const COLORREF inks[] = { RGB(255, 0, 0), RGB(0, 0, 128), RGB(255, 255, 0), RGB(0, 0, 0) };
    int wrong = 0;
    for (int k = 0; k < 7 * 4; k++) {
        const POINT *to = &away[k % 7];
        HDC on[2] = { own, mem[1] };
        COLORREF at[2];
        for (int i = 0; i < 2; i++) {
            HGDIOBJ old = SelectObject(on[i], CreatePen(PS_SOLID, 1, inks[k / 7]));
            PatBlt(on[i], 0, 0, 8, 8, WHITENESS);
            MoveToEx(on[i], 5, 5, NULL);
            LineTo(on[i], to->x, to->y);
            at[i] = GetPixel(on[i], 5, 5);
            DeleteObject(SelectObject(on[i], old));
        }
        if (at[0] != at[1] && !wrong++)
            note("line 5,5 to %d,%d in %x: starts with %x on the screen, %x in memory", (int)to->x, (int)to->y,
                 (unsigned)inks[k / 7], (unsigned)at[0], (unsigned)at[1]);
    }
    ReleaseDC(NULL, own);
    CHECK(!wrong, "%d of 28 lines on the driver's screen start wrong", wrong);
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

/* A bitmap whose pixels have moved to video memory (w32/gdi32/drvbmp.c),
 * which one does that takes all of its picture from the screen: what is drawn
 * on it, by the driver or by GDI, is what a bitmap in memory gets, and comes
 * back when the video memory is needed or goes. A chip's lines may differ
 * from the CPU's: they are then as on the screen. */
static int (WINAPI *in_video)(HBITMAP);         /* 1: moved, 0: not, -1: this driver has none there */
static void (WINAPI *screen_goes)(void), (WINAPI *screen_back)(void);

static int same(const void *a, const void *b, unsigned n)
{
    const BYTE *p = a, *q = b;
    while (n && *p == *q)
        n--, p++, q++;
    return !n;
}

static void moved_bits(HDC dc, HBITMAP b, int i)
{
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), BR_W, -BR_H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    GetDIBits(dc, b, 0, BR_H, brush_bits[i], &bi, DIB_RGB_COLORS);
}

static void moved_scene(HDC dc, int step, HBRUSH br, HDC tile, HDC dib)
{
    static const DWORD rops[] = { PATCOPY, PATINVERT, DSTINVERT, 0x00A000C9, 0x00FA0089, 0x000F0001, 0x00A50065 };
    if (step % 3 == 0)
        brush_scene(dc, step, br, rops[step % 7], tile);
    else if (step % 3 == 1)
        line_scene(dc, step);
    else
        bitmap_scene(dc, step / 3, tile, dib, br);
}

static void moved_more(HDC dc, int step)
{
    BitBlt(dc, 11 + step % 4, 9, 90, 60, dc, 20, 5 + step % 8, SRCCOPY);
    Rectangle(dc, 100, 70, 180 - step % 5, 101);
    Ellipse(dc, 120, 15, 190, 60 + step % 5);
    RoundRect(dc, 10, 80, 70, 115, 12, 10);
    SetTextColor(dc, RGB(128, 0, 0));
    SetBkMode(dc, step & 1 ? TRANSPARENT : OPAQUE);
    TextOutA(dc, 8, 4 + step % 7, "Moved", 5);
    SetBkMode(dc, OPAQUE);
    SetPixel(dc, 3, 3, RGB(255, 0, 0));
}

static int screen_bpp(void)
{
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return bpp;
}

static void t_moved_bitmaps(void)
{
    HMODULE gdi = GetModuleHandleA("GDI32.DLL");
    in_video = (void *)GetProcAddress(gdi, "W98RW_GdiInVideo");
    screen_goes = (void *)GetProcAddress(gdi, "W98RW_GdiScreenAway");
    screen_back = (void *)GetProcAddress(gdi, "W98RW_GdiRestoreMode");
    CHECK(in_video && screen_goes && screen_back, "GDI32's exports");
    DEVMODEA dm = { 0 };
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = screen_bpp() == 8 ? 16 : 8;
    if (ChangeDisplaySettingsA(&dm, CDS_TEST))
        return;                         /* W16DISP.DRV cannot set its mode again */
    static const WORD rows[8] = { 0x81, 0x42, 0x24, 0x18, 0x3C, 0x24, 0x42, 0x81 };
    HDC dc = GetDC(NULL), mem = CreateCompatibleDC(dc), twin = CreateCompatibleDC(dc), tile = CreateCompatibleDC(dc);
    HBITMAP tb = CreateCompatibleBitmap(dc, 64, 48), other = CreateCompatibleBitmap(dc, BR_W, BR_H);
    HBITMAP mono = CreateBitmap(8, 8, 1, 1, rows);
    HGDIOBJ ot = SelectObject(tile, tb), oo = SelectObject(twin, other), om = GetCurrentObject(mem, OBJ_BITMAP);
    HBRUSH br[4] = { CreateSolidBrush(RGB(0, 0, 128)), CreateSolidBrush(RGB(90, 170, 40)), CreatePatternBrush(mono),
                     CreateHatchBrush(HS_DIAGCROSS, RGB(255, 0, 0)) };
    BITMAPINFO di = { { sizeof(BITMAPINFOHEADER), 48, 36, 1, 24, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    BYTE *db;
    HDC dib = CreateCompatibleDC(dc);
    HBITMAP ds = CreateDIBSection(dc, &di, DIB_RGB_COLORS, (void **)&db, NULL, 0);
    HGDIOBJ od = SelectObject(dib, ds);
    for (int i = 0; ds && i < 48 * 36 * 3; i++)
        db[i] = (i / 3 % 48 / 6 + i / 144 / 5) >> i % 3 & 1 ? 255 : 0;
    int bad = 0, moved = 0, none = 0;
    for (int n = 0; n < 42; n++) {
        screen_goes();                  /* W16DISP.DRV's engine counts as a refusal: this forgets it */
        screen_back();
        HBITMAP b = CreateCompatibleBitmap(dc, BR_W, BR_H);
        SelectObject(mem, b);
        PatBlt(tile, 0, 0, 64, 48, WHITENESS);
        PatBlt(tile, 5, 5, 20, 30, BLACKNESS);
        BitBlt(mem, 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
        int at = in_video(b);
        moved += at > 0;
        none += at < 0;
        moved_scene(mem, n, br[n % 4], tile, dib);
        moved_more(mem, n);
        moved_scene(twin, n, br[n % 4], tile, dib);
        moved_more(twin, n);
        moved_bits(dc, other, 1);
        if (n & 1) {                    /* a DOS program takes the screen meanwhile */
            screen_goes();
            CHECK(in_video(b) <= 0, "a bitmap in video memory that is gone");
            screen_back();
        } else {                        /* shown first */
            BitBlt(dc, 0, 0, BR_W, BR_H, mem, 0, 0, SRCCOPY);
            HBITMAP seen = CreateCompatibleBitmap(dc, BR_W, BR_H);
            SelectObject(mem, seen);
            BitBlt(mem, 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
            SelectObject(mem, b);
            moved_bits(dc, seen, 0);
            DeleteObject(seen);
            static DWORD shown[BR_W * BR_H];
            memcpy(shown, brush_bits[0], sizeof shown);
            moved_bits(dc, b, 0);
            CHECK(same(shown, brush_bits[0], sizeof shown), "scene %d on the screen is not the bitmap's", n);
        }
        moved_bits(dc, b, 0);
        if (!same(brush_bits[0], brush_bits[1], sizeof brush_bits[0]) && n % 3 == 1) {   /* as the chip has lines? */
            moved_scene(dc, n, br[n % 4], tile, dib);
            BitBlt(twin, 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
            moved_more(twin, n);
            moved_bits(dc, other, 1);
        }
        int k = 0;
        while (k < BR_W * BR_H && brush_bits[0][k] == brush_bits[1][k])
            k++;
        if (k < BR_W * BR_H && (!bad++ || fills_only))
            note("scene %d: pixel %d,%d is %x in video memory, %x in memory", n, k % BR_W, k / BR_W,
                 (unsigned)brush_bits[0][k], (unsigned)brush_bits[1][k]);
        SelectObject(mem, om);
        DeleteObject(b);
        if (none == 12)                 /* it has none: some take a second to set a mode */
            break;
    }
    CHECK(!bad, "%d of 42 scenes differ in a bitmap in video memory", bad);
    /* CIRRUSMM.DRV makes none; those of other drivers are no use to GDI32,
     * which has given up by now */
    if (!moved && none)
        note("the display driver has no bitmaps in video memory for GDI32");
    else if (moved != 42 && !(fills_only && !moved))
        CHECK(0, "%d of 42 bitmaps moved to video memory", moved);

    /* More than there is room for, and one drawn from so often that the
     * others are old: each keeps its picture, through a change of the mode
     * and the start of DirectDraw too */
    static HBITMAP many[24];
    static BYTE raw[2][BR_W * BR_H * 4];
    int depth = GetDeviceCaps(dc, BITSPIXEL), held = 0;
    screen_goes();
    screen_back();
    for (int i = 0; i < 24; i++) {
        SelectObject(mem, many[i] = CreateCompatibleBitmap(dc, BR_W, BR_H));
        BitBlt(mem, 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
        PatBlt(mem, 0, 0, BR_W, BR_H, i & 1 ? WHITENESS : BLACKNESS);
        PatBlt(mem, i * 7, i * 4, 30, 20, DSTINVERT);
        if (i == 6)
            for (int k = 0; k < 300; k++)
                BitBlt(dc, k % 50, k % 40, 32, 32, mem, 0, 0, SRCCOPY);
        held += in_video(many[i]) > 0;
    }
    int changed = !ChangeDisplaySettingsA(&dm, 0);
    if (changed) {
        pump();
        ChangeDisplaySettingsA(NULL, 0);
        pump();
    }
    if (many[23]) {                     /* the last ones there again */
        BitBlt(mem, 0, 0, BR_W, BR_H, dc, 0, 0, SRCCOPY);
        PatBlt(mem, 0, 0, BR_W, BR_H, WHITENESS);
        PatBlt(mem, 23 * 7, 23 * 4, 30, 20, DSTINVERT);
    }
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    CHECK(in_video(many[23]) <= 0, "DirectDraw did not get the video memory back");
    for (int i = bad = 0; i < 24; i++) {
        int size = BR_W * BR_H * depth / 8;
        SelectObject(twin, many[i]);
        CHECK(GetPixel(twin, i * 7 + 3, i * 4 + 3) == (i & 1 ? 0 : RGB(255, 255, 255)), "GetPixel in bitmap %d", i);
        SelectObject(twin, other);
        PatBlt(twin, 0, 0, BR_W, BR_H, i & 1 ? WHITENESS : BLACKNESS);
        PatBlt(twin, i * 7, i * 4, 30, 20, DSTINVERT);
        GetBitmapBits(many[i], size, raw[0]);
        GetBitmapBits(other, size, raw[1]);
        bad += !same(raw[0], raw[1], (unsigned)size);
        SelectObject(mem, om);
        DeleteObject(many[i]);
    }
    CHECK(!bad, "%d of 24 bitmaps lost their pictures", bad);
    IDirectDraw_Release(dd);
    note("bitmaps in video memory: %d scenes, %d of 24 at once, mode changed: %d", moved, held, changed);
    SelectObject(dib, od);
    SelectObject(tile, ot);
    SelectObject(twin, oo);
    for (int i = 0; i < 4; i++)
        DeleteObject(br[i]);
    DeleteObject(ds);
    DeleteObject(tb);
    DeleteObject(other);
    DeleteObject(mono);
    DeleteDC(dib);
    DeleteDC(tile);
    DeleteDC(twin);
    DeleteDC(mem);
    ReleaseDC(NULL, dc);
    InvalidateRect(NULL, NULL, TRUE);
    pump();
    Sleep(300);                         /* the other programs paint their windows, too */
    pump();
}
