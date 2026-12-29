/* APIPROBE, groups bounds (SetBoundsRect), pics (monochrome pictures,
 * colours, sections, empty shapes) and dclife (whose DC is it): the rules
 * of docs/cleanroom/metafile-dc.md and docs/testing/win32.md.
 * Nothing here depends on the desktop's depth or size.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static HDC memory_dc(HBITMAP b)
{
    HDC d = CreateCompatibleDC(0);
    SelectObject(d, b);
    return d;
}

static void drop_dc(HDC d)
{
    HGDIOBJ b = GetCurrentObject(d, OBJ_BITMAP);
    DeleteDC(d);
    DeleteObject(b);
}

static HBITMAP like_screen(int w, int h)
{
    HDC s = GetDC(0);
    HBITMAP b = CreateCompatibleBitmap(s, w, h);
    ReleaseDC(0, s);
    return b;
}

/* a top-down section; two colours when bits is 1 */
static HBITMAP section(int w, int h, int bits, COLORREF zero, COLORREF one)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    void *p;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = -h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bits;
    for (int i = 0; bits == 8 && i < 256; i++)
        bi.c[i].rgbRed = bi.c[i].rgbGreen = bi.c[i].rgbBlue = (BYTE)i;
    if (bits == 1) {
        bi.c[0] = (RGBQUAD){ GetBValue(zero), GetGValue(zero), GetRValue(zero), 0 };
        bi.c[1] = (RGBQUAD){ GetBValue(one), GetGValue(one), GetRValue(one), 0 };
    }
    return CreateDIBSection(0, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, 0, 0);
}

/* ---- bounds ---- */

static void told(const char *what, HDC d)
{
    RECT r = { 9, 9, 9, 9 };
    UINT k = GetBoundsRect(d, &r, DCB_RESET);
    if (k & DCB_SET && (k & DCB_SET) == DCB_SET)
        say("API bounds %s: %x %ld,%ld,%ld,%ld", what, k, r.left, r.top, r.right, r.bottom);
    else
        say("API bounds %s: %x", what, k);
}

void bounds(void)
{
    static const POINT p[3] = { { 5, 6 }, { 20, 30 }, { 40, 9 } };
    static const char *const pens[] = { "thin", "no pen", "wide" };
    HDC d = memory_dc(like_screen(100, 80));
    RECT r = { 10, 20, 40, 50 };
    char n[80];

    say("API bounds SetBoundsRect set: %x", SetBoundsRect(d, &r, DCB_SET));
    told("set", d);
    SetRect(&r, 20, 20, 10, 10);
    say("API bounds SetBoundsRect turned: %x", SetBoundsRect(d, &r, DCB_SET));
    told("turned", d);
    say("API bounds SetBoundsRect on: %x", SetBoundsRect(d, 0, DCB_RESET | DCB_ENABLE));
    SetRect(&r, 8, 8, 23, 23);
    say("API bounds SetBoundsRect add: %x", SetBoundsRect(d, &r, DCB_ACCUMULATE));
    int saved = SaveDC(d);
    SetBoundsRect(d, 0, DCB_DISABLE);
    Rectangle(d, 1, 1, 60, 60);
    RestoreDC(d, saved);
    told("off", d);
    SetBoundsRect(d, 0, DCB_RESET | DCB_ENABLE);

    for (int k = 0; k < 3; k++) {
        HPEN pen = k == 0 ? GetStockObject(BLACK_PEN) : k == 1 ? GetStockObject(NULL_PEN) : CreatePen(PS_SOLID, 3, 0);
        SelectObject(d, pen);
#define DRAWN(call) call; wsprintfA(n, "%s %s", pens[k], #call); told(n, d);
        DRAWN(Rectangle(d, 2, 2, 14, 14))
        DRAWN(Rectangle(d, 2, 2, 2, 8))
        DRAWN(Ellipse(d, 2, 2, 14, 14))
        DRAWN(RoundRect(d, 2, 2, 14, 14, 3, 3))
        DRAWN((MoveToEx(d, 3, 4, 0), LineTo(d, 30, 20)))
        DRAWN(Polyline(d, p, 3))
        DRAWN(Polygon(d, p, 3))
        DRAWN(Arc(d, 2, 2, 30, 30, 0, 0, 9, 9))
#undef DRAWN
        SelectObject(d, GetStockObject(BLACK_PEN));
        DeleteObject(pen);
    }
#define DRAWN(call) call; told(#call, d);
    DRAWN(PatBlt(d, 1, 2, 3, 4, PATCOPY))
    DRAWN(PatBlt(d, 50, 50, -10, -11, PATCOPY))
    DRAWN(BitBlt(d, 10, 11, 30, 31, d, 0, 0, SRCCOPY))
    DRAWN(SetPixel(d, 7, 8, 0))
    HRGN g = CreateRectRgn(5, 6, 20, 21);
    DRAWN(FillRgn(d, g, GetStockObject(BLACK_BRUSH)))
    SelectClipRgn(d, g);
    DRAWN(Rectangle(d, 0, 0, 60, 60))
#undef DRAWN
    DeleteObject(g);
    drop_dc(d);
}

/* ---- pics ---- */

#define RAMPS 9
/* a row of 256 pixels, darker to lighter in one way or another */
static COLORREF ramp(int x, int y)
{
    static const BYTE from[RAMPS][3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 255, 0, 0 },
                                         { 0, 0, 255 }, { 255, 0, 0 }, { 0, 128, 64 }, { 0, 170, 0 } };
    static const BYTE along[RAMPS] = { 7, 1, 2, 4, 2, 2, 4, 1, 1 };     /* which of R, G, B change */
    return RGB(from[y][0] | (along[y] & 1 ? x : 0), from[y][1] | (along[y] & 2 ? x : 0),
               from[y][2] | (along[y] & 4 ? x : 0));
}

/* where the pixels of each row change */
static void rows(const char *what, HDC d)
{
    char line[600];
    int n = 0;
    for (int y = 0; y < RAMPS; y++) {
        COLORREF was = GetPixel(d, 0, y);
        n += wsprintfA(line + n, " %lx", was);
        for (int x = 1, k = 0; x < 256; x++) {
            COLORREF c = GetPixel(d, x, y);
            if (c != was && k++ < 5)
                n += wsprintfA(line + n, ",%d", x);
            was = c;
        }
    }
    say("API pics %s:%s", what, line);
}

static void monochrome(void)
{
    static const COLORREF bk[] = { 0xFFFFFF, 0x404040, 0 };
    char n[80];
    HDC from = memory_dc(section(256, RAMPS, 24, 0, 0));
    for (int y = 0; y < RAMPS; y++)
        for (int x = 0; x < 256; x++)
            SetPixel(from, x, y, ramp(x, y));
    for (int k = 0; k < 4; k++) {
        static const char *const names[] = { "bitmap", "black and white", "white and black", "blue and red" };
        HDC to = memory_dc(k == 0 ? CreateBitmap(256, RAMPS, 1, 1, 0) :
                           section(256, RAMPS, 1, k == 1 ? 0 : k == 2 ? 0xFFFFFF : 0xFF0100, k == 1 ? 0xFFFFFF : k == 2 ? 0 : 0xFF));
        for (int b = 0; b < 3; b++) {
            SetBkColor(from, bk[b]);
            BitBlt(to, 0, 0, 256, RAMPS, from, 0, 0, SRCCOPY);
            wsprintfA(n, "BitBlt to %s, background %lx", names[k], bk[b]);
            rows(n, to);
        }
        for (int y = 0; y < RAMPS; y++)
            for (int x = 0; x < 256; x++)
                SetPixel(to, x, y, ramp(x, y));
        wsprintfA(n, "SetPixel to %s", names[k]);
        rows(n, to);
        drop_dc(to);
    }
    drop_dc(from);
}

/* what the high byte of a COLORREF does */
static void colours(void)
{
    static const COLORREF c[] = { 0x01000000, 0x01000001, 0x01000007, 0x01000013, 0x01000014, 0x02112233,
                                  0x03112233, 0x80112233, 0xFF112233, 0x00112233 };
    HDC d = memory_dc(section(8, 8, 24, 0, 0));
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        SetPixel(d, 0, 0, c[i]);
        COLORREF a = GetPixel(d, 0, 0);
        HBRUSH b = CreateSolidBrush(c[i]);
        SelectObject(d, b);
        PatBlt(d, 0, 0, 8, 8, PATCOPY);
        SelectObject(d, GetStockObject(WHITE_BRUSH));
        DeleteObject(b);
        say("API pics colour %08lx: pixel %06lx brush %06lx", c[i], a, GetPixel(d, 0, 0));
    }
    drop_dc(d);
}

static void sections(void)
{
    static const struct { WORD bits; DWORD how, mask[3]; } k[] = {
        { 16, BI_BITFIELDS, { 0x7C00, 0x3E0, 0x1F } }, { 16, BI_BITFIELDS, { 0xF800, 0x7E0, 0x1F } },
        { 16, BI_BITFIELDS, { 0xF00, 0xF0, 0xF } }, { 16, BI_BITFIELDS, { 0x1F, 0x3E0, 0x7C00 } },
        { 32, BI_BITFIELDS, { 0xFF0000, 0xFF00, 0xFF } }, { 32, BI_BITFIELDS, { 0xFF, 0xFF00, 0xFF0000 } },
        { 32, BI_BITFIELDS, { 0x3FF00000, 0xFFC00, 0x3FF } }, { 8, BI_RLE8, { 0 } }, { 2, BI_RGB, { 0 } },
        { 15, BI_RGB, { 0 } } };
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
        struct { BITMAPINFOHEADER h; DWORD c[256]; } bi;
        void *p = 0;
        memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = bi.h.biHeight = 8;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = k[i].bits;
        bi.h.biCompression = k[i].how;
        bi.h.biSizeImage = 64;
        for (int m = 0; m < 3; m++)
            bi.c[m] = k[i].mask[m];
        HBITMAP b = CreateDIBSection(0, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, 0, 0);
        say("API pics section %u bits, %lu, %lx: %d %d", k[i].bits, k[i].how, k[i].mask[0], b != 0, p != 0);
        if (b)
            DeleteObject(b);
    }
}

static int painted(HDC d)
{
    int n = 0;
    for (int y = 0; y < 30; y++)
        for (int x = 0; x < 30; x++)
            n += GetPixel(d, x, y) != 0xFFFFFF;
    return n;
}

static void shapes(void)
{
    static const RECT at[] = { { 10, 5, 10, 15 }, { 10, 5, 15, 5 }, { 10, 5, 11, 6 }, { 10, 5, 11, 15 },
                               { 10, 5, 15, 6 }, { 10, 5, 9, 15 }, { 10, 5, 8, 3 } };
    HDC d = memory_dc(section(30, 30, 24, 0, 0));
    SelectObject(d, GetStockObject(GRAY_BRUSH));
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) {
        int n[4];
        for (int s = 0; s < 4; s++) {
            PatBlt(d, 0, 0, 30, 30, WHITENESS);
            if (s == 0)
                Rectangle(d, at[i].left, at[i].top, at[i].right, at[i].bottom);
            else if (s == 1)
                Ellipse(d, at[i].left, at[i].top, at[i].right, at[i].bottom);
            else if (s == 2)
                RoundRect(d, at[i].left, at[i].top, at[i].right, at[i].bottom, 3, 3);
            else
                FrameRect(d, &at[i], GetStockObject(BLACK_BRUSH));
            n[s] = painted(d);
        }
        say("API pics shape %ld by %ld: Rectangle %d Ellipse %d RoundRect %d FrameRect %d", at[i].right - at[i].left,
            at[i].bottom - at[i].top, n[0], n[1], n[2], n[3]);
    }

    static const DWORD rop[] = { SRCCOPY, SRCPAINT, PATPAINT, PATCOPY, DSTINVERT, BLACKNESS };
    for (unsigned i = 0; i < sizeof rop / sizeof *rop; i++) {
        PatBlt(d, 0, 0, 30, 30, WHITENESS);
        int r = PatBlt(d, 0, 0, 8, 8, rop[i]);
        COLORREF c = GetPixel(d, 0, 0);
        PatBlt(d, 0, 0, 30, 30, WHITENESS);
        int q = BitBlt(d, 0, 0, 8, 8, 0, 0, 0, rop[i]);
        say("API pics no source %08lx: PatBlt %d %06lx BitBlt %d", rop[i], r, c, q);
    }

    /* a pattern larger than 8x8 goes with SetBrushOrgEx at once */
    WORD bits[16];
    for (int i = 0; i < 16; i++)
        bits[i] = i ? 0xFFFF : 0xFF7F;
    HBITMAP m = CreateBitmap(16, 16, 1, 1, bits);
    HBRUSH b = CreatePatternBrush(m);
    SetBrushOrgEx(d, 0, 0, 0);
    SelectObject(d, b);
    for (int k = 0; k < 3; k++) {
        SetBrushOrgEx(d, k * 2, k * 3, 0);
        PatBlt(d, 0, 0, 16, 16, PATCOPY);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                if (!GetPixel(d, x, y))
                    say("API pics origin %d,%d: %d,%d", k * 2, k * 3, x, y);
    }
    SelectObject(d, GetStockObject(WHITE_BRUSH));
    DeleteObject(b);
    DeleteObject(m);
    drop_dc(d);

    for (int type = 0; type < 2; type++)
        for (UINT style = BS_SOLID; style <= BS_HATCHED; style++) {
            LOGBRUSH l = { style, 0x1020, 0 };
            char line[16];
            for (int e = PS_SOLID; e <= PS_INSIDEFRAME; e++) {
                HPEN h = ExtCreatePen((type ? PS_GEOMETRIC : PS_COSMETIC) | e, type ? 3 : 1, &l, 0, 0);
                line[e] = h ? '1' : '0';
                line[e + 1] = 0;
                if (h)
                    DeleteObject(h);
            }
            say("API pics ExtCreatePen %s, brush %u: %s", type ? "geometric" : "cosmetic", style, line);
        }
}

void pics(void)
{
    monochrome();
    colours();
    sections();
    shapes();
}

/* ---- dclife ---- */

void dclife(void)
{
    static const UINT styles[] = { 0, CS_OWNDC, CS_CLASSDC };
    for (int i = 0; i < 3; i++)
        for (int whole = 0; whole < 2; whole++) {
            WNDCLASSA c;
            char name[16];
            memset(&c, 0, sizeof c);
            wsprintfA(name, "dclife%d%d", i, whole);
            c.style = styles[i];
            c.lpfnWndProc = DefWindowProcA;
            c.lpszClassName = name;
            RegisterClassA(&c);
            HWND w = CreateWindowA(name, "", WS_POPUP | WS_VISIBLE, 0, 0, 100, 100, 0, 0, 0, 0);
            HDC d = whole ? GetWindowDC(w) : GetDC(w);
            const char *what = whole ? "window" : "client";
            BOOL r = DeleteDC(d);
            say("API dclife %x %s DeleteDC: %d type %lu", styles[i], what, r, GetObjectType(d));
            int first = ReleaseDC(w, d);
            DWORD type = GetObjectType(d);
            int again = ReleaseDC(w, d);
            say("API dclife %x %s ReleaseDC: %d type %lu then %d", styles[i], what, first, type, again);
            DestroyWindow(w);
            UnregisterClassA(name, 0);
        }
    HDC d = CreateCompatibleDC(0);
    BOOL r = DeleteDC(d);
    CLR;
    BOOL q = DeleteDC(d);
    const char *e = err();
    say("API dclife memory: %d type %lu then %d %s", r, GetObjectType(d), q, e);
}
