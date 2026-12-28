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
}

static void screen_dc(void)
{
    HDC dc = GetDC(NULL);
    if (!dc || !ReleaseDC(NULL, dc) || GetObjectType(dc) != OBJ_DC)
        fail(128, "released screen DC stays a DC");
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
    bi.rgb[0] = 0x001f;
    bi.rgb[2] = 0xf800;
    b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (b) {
        DeleteObject(b);
        fail(128, "BGR565 DIB refused");
    }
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
    screen_dc();
    masks();
    round_trip();
}

#ifdef ALONE
#define ALONE_GOES_ON
#include "alone.h"
ALONE_MAIN("FORMATS", test_formats())
#endif
