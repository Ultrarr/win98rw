/* SPDX-License-Identifier: GPL-2.0-or-later
 * The five USER32 and GDI32 groups that do not finish on Windows 98 SE.
 * Build with -DALONE to run these cases on either system. */
#include "guitest.h"

static void text_formats(void)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
    char *p = g ? GlobalLock(g) : NULL;
    if (!p) {
        fail(128, "allocate clipboard text");
        return;
    }
    lstrcpyA(p, "Clip text");
    GlobalUnlock(g);
    if (!OpenClipboard(NULL) || !EmptyClipboard() || !SetClipboardData(CF_TEXT, g))
        fail(128, "publish ANSI text");
    if (CountClipboardFormats() != 1 || IsClipboardFormatAvailable(CF_OEMTEXT))
        fail(128, "formats before CloseClipboard");
    if (!CloseClipboard() || !OpenClipboard(NULL))
        fail(128, "reopen the clipboard");
    UINT pri[] = { CF_BITMAP, CF_UNICODETEXT, CF_OEMTEXT };
    if (CountClipboardFormats() != 3 || !IsClipboardFormatAvailable(CF_LOCALE) ||
        !IsClipboardFormatAvailable(CF_OEMTEXT) || IsClipboardFormatAvailable(CF_UNICODETEXT) ||
        GetClipboardData(CF_UNICODETEXT) || GetPriorityClipboardFormat(pri, 3) != CF_OEMTEXT)
        fail(128, "CF_TEXT adds locale and OEM text only");
    HANDLE o = GetClipboardData(CF_OEMTEXT);
    char *op = o ? GlobalLock(o) : NULL;
    if (!op || !same(op, "Clip text"))
        fail(128, "OEM text made from ANSI text");
    if (op) GlobalUnlock(o);
    EmptyClipboard();
    CloseClipboard();
}

static void cursor_copy(void)
{
    BYTE mask[128] = {0};
    HCURSOR c = CreateCursor(GetModuleHandleA(NULL), 3, 4, 32, 32, mask, mask);
    if (!c || CopyImage(c, IMAGE_CURSOR, 32, 32, LR_COPYRETURNORG) != c)
        fail(128, "CopyImage at the cursor's own size");
    HCURSOR small = CopyImage(c, IMAGE_CURSOR, 16, 16, LR_COPYRETURNORG);
    ICONINFO info;
    if (!small || small == c || !GetIconInfo(small, &info))
        fail(128, "copy a cursor at half size");
    else {
        if (!info.fIcon)
            fail(128, "a resized cursor is an icon");
        DeleteObject(info.hbmMask);
        if (info.hbmColor) DeleteObject(info.hbmColor);
        DestroyIcon(small);
    }
    DestroyCursor(c);
    if (LoadCursorA(NULL, MAKEINTRESOURCEA(0)) || LoadCursorA(NULL, MAKEINTRESOURCEA(1)) ||
        LoadCursorA(NULL, MAKEINTRESOURCEA(32640)) || LoadCursorA(NULL, MAKEINTRESOURCEA(32641)) ||
        LoadCursorA(NULL, MAKEINTRESOURCEA(32647)) || !LoadCursorA(NULL, IDC_ARROW))
        fail(128, "missing system cursor returned the arrow");
}

static void half_size(void)
{
    struct { BITMAPINFOHEADER h; DWORD colors[2]; } bi = {
        { sizeof(BITMAPINFOHEADER), 4, 4, 1, 16, BI_RGB, 0, 0, 0, 0, 0 },
        { 0, 0xffffff }
    };
    HDC dc = CreateCompatibleDC(NULL);
    for (int mono = 0; mono <= 1; mono++) {
        bi.h.biBitCount = mono ? 1 : 16;
        void *bits = NULL;
        HBITMAP src = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (!src || !bits) {
            fail(128, "source for CopyImage");
            break;
        }
        if (mono) {
            DWORD *p = bits;
            p[0] = 0xf0; p[1] = 0x70; p[2] = 0xd0; p[3] = 0xf0;
        } else {
            for (int i = 0; i < 16; i++)
                ((WORD *)bits)[i] = (WORD)((i + 1) << 5);
        }
        HBITMAP dst = CopyImage(src, IMAGE_BITMAP, 2, 2, LR_CREATEDIBSECTION);
        BITMAP bm;
        if (!dst || !GetObjectA(dst, sizeof bm, &bm) || bm.bmBitsPixel != (mono ? 1 : 24))
            fail(128, "depth of a half-size DIB");
        else {
            HGDIOBJ old = SelectObject(dc, dst);
            if (GetPixel(dc, 0, 0) != (mono ? 0xffffff : 0x5000) ||
                GetPixel(dc, 1, 0) != (mono ? 0 : 0x6000) ||
                GetPixel(dc, 0, 1) != (mono ? 0 : 0x1000) ||
                GetPixel(dc, 1, 1) != (mono ? 0xffffff : 0x2000))
                fail(128, mono ? "monochrome reduction" : "RGB555 reduction");
            SelectObject(dc, old);
        }
        if (dst) DeleteObject(dst);
        DeleteObject(src);
    }
    DeleteDC(dc);
}

static void screen_dc(void)
{
    HDC dc = GetDC(NULL);
    int x = GetDeviceCaps(dc, HORZRES), y = GetDeviceCaps(dc, VERTRES), colors = GetDeviceCaps(dc, NUMCOLORS);
    if (!dc || !x || !y || !colors || GetDeviceCaps(dc, DESKTOPHORZRES) ||
        GetDeviceCaps(dc, DESKTOPVERTRES) || GetDeviceCaps(dc, VREFRESH))
        fail(128, "screen capabilities");
    if (!ReleaseDC(NULL, dc) || GetObjectType(dc) != OBJ_DC ||
        GetDeviceCaps(dc, HORZRES) != x || GetDeviceCaps(dc, VERTRES) != y || GetDeviceCaps(dc, NUMCOLORS) != colors)
        fail(128, "released screen DC retains its capabilities");
}

static void mono_pattern(HDC dc, HBITMAP bm, int w, int h)
{
    WORD rows[16], bits[8];
    for (int y = 0; y < h; y++)
        rows[y] = y & 1 ? 0xaaaa : 0x5555;
    HBITMAP tile = CreateBitmap(w, h, 1, 1, rows);
    HBRUSH brush = CreatePatternBrush(tile);
    HGDIOBJ prev = SelectObject(dc, brush);
    static const struct { COLORREF text, bk; WORD first, second; } small[] = {
        { 0xffffff, 0, 0xaaaa, 0x5555 },
        { 0x808080, 0xffffff, 0xffff, 0xffff },
        { PALETTEINDEX(1), PALETTEINDEX(2), 0xaaaa, 0x5555 },
        { PALETTEINDEX(0), PALETTEINDEX(255), 0, 0 }
    };
    for (unsigned i = 0; i < sizeof small / sizeof small[0]; i++) {
        SetTextColor(dc, small[i].text);
        SetBkColor(dc, small[i].bk);
        int large = w > 8 || h > 8;
        WORD first = large ? 0x5555 : small[i].first, second = large ? 0xaaaa : small[i].second;
        if (!prev || !PatBlt(dc, 0, 0, 16, 8, WHITENESS) || !PatBlt(dc, 0, 0, 16, 8, PATCOPY) ||
            GetBitmapBits(bm, sizeof bits, bits) != sizeof bits || bits[0] != first || bits[1] != second)
            fail(128, "monochrome pattern size and DC colours");
    }
    if (prev) SelectObject(dc, prev);
    if (brush) DeleteObject(brush);
    if (tile) DeleteObject(tile);
}

static void mono_answers(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateBitmap(16, 8, 1, 1, NULL);
    HGDIOBJ old = SelectObject(dc, bm);
    static const struct { COLORREF request, answer, pixel; } cases[] = {
        { 0x7e7e7e, 0x7e000000, 0 },
        { 0x7f7f7f, 0x7fffffff, 0xffffff },
        { 0xff0000, 0xff0000, 0 },
        { 0xff8000, 0xff8000, 0xffffff }
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (!old || GetNearestColor(dc, cases[i].request) != cases[i].answer ||
            SetPixel(dc, 0, 0, cases[i].request) != cases[i].answer ||
            GetPixel(dc, 0, 0) != cases[i].pixel)
            fail(128, "monochrome pixel and returned colour");
    mono_pattern(dc, bm, 8, 8);
    mono_pattern(dc, bm, 16, 8);
    mono_pattern(dc, bm, 8, 16);
    if (old) SelectObject(dc, old);
    if (bm) DeleteObject(bm);
    DeleteDC(dc);
}

static void masks(void)
{
    struct { BITMAPINFOHEADER h; DWORD rgb[3]; } bi = {
        { sizeof(BITMAPINFOHEADER), 4, 4, 1, 16, BI_BITFIELDS, 0, 0, 0, 0, 0 },
        { 0xf800, 0x07e0, 0x001f }
    };
    void *bits;
    HBITMAP b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!b) fail(128, "RGB565 DIB");
    DeleteObject(b);
    static const struct { WORD depth; DWORD r, g, b; } rejected[] = {
        { 16, 0x001f, 0x07e0, 0xf800 },
        { 16, 0x000f, 0x00f0, 0x0f00 },
        { 16, 0x0f00, 0x00f0, 0x000f },
        { 32, 0x0000ff, 0x00ff00, 0xff0000 },
        { 32, 0x3ff00000, 0x000ffc00, 0x000003ff },
        { 32, 0x00003f, 0x000fc0, 0x03f000 },
        { 32, 0x03f000, 0x000fc0, 0x00003f }
    };
    for (unsigned i = 0; i < sizeof rejected / sizeof rejected[0]; i++) {
        bi.h.biBitCount = rejected[i].depth;
        bi.rgb[0] = rejected[i].r;
        bi.rgb[1] = rejected[i].g;
        bi.rgb[2] = rejected[i].b;
        bits = (void *)1;
        b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (b) DeleteObject(b);
        if (b || bits) fail(128, "unsupported DIB masks must clear both outputs");
    }
}

static void small_patterns(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ old = GetCurrentObject(dc, OBJ_BRUSH);
    for (int i = 0; i < 3; i++) {
        int w = i == 0 ? 7 : 8, h = i == 1 ? 7 : 8;
        struct { BITMAPINFOHEADER hdr; RGBQUAD pal[2]; DWORD bits[8]; } dib = {
            { sizeof(BITMAPINFOHEADER), w, h, 1, 1, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } }, { 0 }
        };
        HBITMAP tile = CreateBitmap(w, h, 1, 1, NULL);
        HBRUSH brushes[2] = { CreatePatternBrush(tile), CreateDIBPatternBrushPt(&dib, DIB_RGB_COLORS) };
        for (int j = 0; j < 2; j++) {
            SetLastError(3333);
            HGDIOBJ prev = SelectObject(dc, brushes[j]);
            DWORD error = GetLastError();
            if (!old || !brushes[j] || prev != (i == 2 ? old : NULL) ||
                GetCurrentObject(dc, OBJ_BRUSH) != (i == 2 ? brushes[j] : old) || (i != 2 && error != 3333))
                fail(128, "selecting a small DDB or DIB pattern brush");
            if (i == 0) {
                HDC w = CreateMetaFileA(NULL), e = CreateEnhMetaFileA(NULL, NULL, NULL, NULL);
                if (!w || !e || !SelectObject(w, brushes[j]) || SelectObject(e, brushes[j]))
                    fail(128, "small pattern brush on WMF and EMF DCs");
                if (w) DeleteMetaFile(CloseMetaFile(w));
                if (e) DeleteEnhMetaFile(CloseEnhMetaFile(e));
            }
            SelectObject(dc, old);
            DeleteObject(brushes[j]);
        }
        DeleteObject(tile);
    }
    DeleteDC(dc);
}

static void round_trip(void)
{
    HDC dc = GetDC(NULL);
    HDC rec = CreateEnhMetaFileA(dc, NULL, NULL, "GUITEST\0original\0");
    RECT vis;
    if (GetDeviceCaps(rec, TECHNOLOGY) != DT_RASDISPLAY)
        fail(138, "an enhanced metafile reports the display");
    if (GetClipBox(rec, &vis) != SIMPLEREGION || vis.right != GetSystemMetrics(SM_CXSCREEN) ||
        vis.bottom != GetSystemMetrics(SM_CYSCREEN) || !PtVisible(rec, 5, 5))
        fail(138, "an enhanced metafile sees the screen");
    Rectangle(rec, 1, 2, 30, 40);
    HENHMETAFILE e = CloseEnhMetaFile(rec);
    UINT n = GetWinMetaFileBits(e, 0, NULL, MM_ANISOTROPIC, dc);
    BYTE *bits = n ? HeapAlloc(GetProcessHeap(), 0, n) : NULL;
    HENHMETAFILE back = bits && GetWinMetaFileBits(e, n, bits, MM_ANISOTROPIC, dc) == n ?
        SetWinMetaFileBits(n, bits, dc, NULL) : NULL;
    char s[32] = {0};
    if (!back || GetEnhMetaFileDescriptionA(back, sizeof s, s) != sizeof("GUITEST\0original\0") ||
        !same(s, "GUITEST") || !same(s + 8, "original"))
        fail(128, "a WMF carries the original EMF description");
    if (back) DeleteEnhMetaFile(back);
    if (bits) HeapFree(GetProcessHeap(), 0, bits);
    DeleteEnhMetaFile(e);
    ReleaseDC(NULL, dc);
}

void test_formats(void)
{
    text_formats();
    cursor_copy();
    half_size();
    screen_dc();
    masks();
    mono_answers();
    small_patterns();
    round_trip();
}

#ifdef ALONE
#define ALONE_GOES_ON
#include "alone.h"
ALONE_MAIN("FORMATS", test_formats())
#endif
