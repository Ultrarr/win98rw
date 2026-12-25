/* SPDX-License-Identifier: GPL-2.0-or-later
 * Text on the screen and on bitmaps of 8 to 32 bits has the pixels of the
 * same text on a bitmap of one bit, which GDI32 draws pixel by pixel:
 * strings of all lengths in several fonts, cut by a region, with a rectangle,
 * with and without the background, with the program's own spacing. On the
 * screen a string goes through the chip (w32/gdi32/draw/textrows.inc).
 * STRINGS [/T]: 600 strings and 300 of a few characters, or 100 and 50. Not a part of GUITEST, whose DOS window
 * needs the memory that these fonts and bitmaps keep, on the 486 with 20 MB. */
#include "guitest/alone.h"

enum { SW = 1100, SH = 48, SURFACES = 5, FONTS = 9 };
static DWORD seed = 98;
static int below(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16 & 0x7FFF) % (DWORD)n);
}

static HDC surface(HDC screen, int bits, void **px)
{
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = SW;
    bi.h.biHeight = -SH;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bits;
    for (int i = 0; i < 256; i++) {     /* the first 8: the colours used here */
        bi.c[i].rgbRed = i & 1 ? 255 : 0;
        bi.c[i].rgbGreen = i & 2 ? 255 : 0;
        bi.c[i].rgbBlue = i & 4 ? 255 : 0;
    }
    if (bits == 1)
        bi.c[1] = bi.c[7];
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP b = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, px, NULL, 0);
    if (!dc || !b || !SelectObject(dc, b))
        fail(299, "text on all surfaces: setup");
    return dc;
}

static struct text_case {
    char text[100];
    INT dx[100];
    int n, x, y, font, extra, own, opaque, cut;
    UINT opt;
    RECT r;
    COLORREF ink, back;
} c;

static void make_case(int k, int brief)
{
    c.n = k % 8 ? below(k % 3 ? 30 : 100) : 1;
    for (int i = 0; i < c.n; i++) {
        c.text[i] = (char)(below(4) ? 'a' + below(26) : ' ' + below(224));
        c.dx[i] = below(20);
    }
    c.x = below(60) - 20;
    c.y = below(24) - 10;
    c.font = below(FONTS);
    c.own = !below(5);
    c.extra = below(6) ? 0 : below(5) - 2;
    c.opaque = below(3) > 0;
    c.cut = !below(3);
    c.opt = below(3) ? 0 : (UINT)(below(4) * 2);        /* ETO_OPAQUE 2, ETO_CLIPPED 4 */
    SetRect(&c.r, below(60) - 20, below(20) - 10, 100 + below(SW), 10 + below(SH));
    c.ink = RGB(below(2) * 255, below(2) * 255, below(2) * 255);
    c.back = RGB(below(2) * 255, below(2) * 255, below(2) * 255);
    if (brief) {                        /* text_plain's short way */
        c.n = 1 + below(6);
        c.x = below(60);
        c.y = below(5);
        c.own = c.extra = c.cut = 0;
        c.opt = 0;
    }
}

static void draw(HDC dc, HFONT f, HRGN cut, COLORREF ink, COLORREF back, COLORREF under, int opaque)
{
    RECT all = { 0, 0, SW, SH };
    HBRUSH b = CreateSolidBrush(under);
    HGDIOBJ old = SelectObject(dc, f);
    FillRect(dc, &all, b);
    DeleteObject(b);
    SetTextColor(dc, ink);
    SetBkColor(dc, back);
    SetBkMode(dc, opaque ? OPAQUE : TRANSPARENT);
    SetTextCharacterExtra(dc, c.extra);
    SelectClipRgn(dc, c.cut ? cut : NULL);
    ExtTextOutA(dc, c.x, c.y, c.opt, c.opt ? &c.r : NULL, c.text, (UINT)c.n, c.own ? c.dx : NULL);
    SelectClipRgn(dc, NULL);
    SelectObject(dc, old);
    GdiFlush();
}

static void test_strings(int cases)
{
    static const struct { int h, w, weight; BYTE slant; const char *name; } fonts[FONTS] = {
        { -11, 0, 400, 0, "MS Sans Serif" }, { -13, 0, 400, 0, "Arial" }, { 15, 0, 400, 0, "Fixedsys" },
        { -12, 0, 400, 0, "Courier New" }, { -16, 0, 400, 1, "Times New Roman" }, { -40, 0, 700, 0, "Arial" },
        { -13, 0, 700, 1, "MS Sans Serif" }, { -26, 0, 400, 0, "MS Sans Serif" }, { -9, 0, 400, 0, "Arial" } };
    DWORD *want = VirtualAlloc(NULL, SW * SH * sizeof *want, MEM_COMMIT, PAGE_READWRITE);
    static const COLORREF colour[2] = { 0, 0xFFFFFF };
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN), SH, NULL, NULL, NULL, NULL);
    pump();
    HDC dc[SURFACES], ink, box, all;
    BYTE *px, *inkp, *boxp;
    DWORD *got;
    HFONT f[FONTS];
    char msg[80];
    dc[0] = GetDC(w);
    for (int i = 1; i < SURFACES; i++)
        dc[i] = surface(dc[0], i * 8, (void **)&px);
    ink = surface(dc[0], 1, (void **)&inkp);
    box = surface(dc[0], 1, (void **)&boxp);
    all = surface(dc[0], 32, (void **)&got);
    for (int i = 0; i < FONTS; i++)
        f[i] = CreateFontA(fonts[i].h, fonts[i].w, 0, 0, fonts[i].weight, fonts[i].slant, 0, 0, 0, 0, 0, 0, 0, fonts[i].name);
    for (int k = 0; k < cases * 3 / 2; k++) {
        make_case(k, k >= cases);
        /* four rectangles, with a gap between them */
        HRGN cut = CreateRectRgn(c.r.left + 11, 3, 200 + c.r.left, 17), more = CreateRectRgn(90, 14, 90 + c.r.right / 2, 40);
        CombineRgn(cut, cut, more, RGN_XOR);
        const COLORREF under = RGB(255 * (k & 1), 255 * (k >> 1 & 1), 255);
        draw(ink, f[c.font], cut, colour[0], colour[1], colour[1], 0);
        draw(box, f[c.font], cut, colour[0], colour[0], colour[1], c.opaque);
        const DWORD px_ink = (DWORD)(GetRValue(c.ink) << 16 | GetGValue(c.ink) << 8 | GetBValue(c.ink));
        const DWORD px_back = (DWORD)(GetRValue(c.back) << 16 | GetGValue(c.back) << 8 | GetBValue(c.back));
        const DWORD px_under = (DWORD)(GetRValue(under) << 16 | GetGValue(under) << 8 | GetBValue(under));
        for (int y = 0; y < SH; y++)
            for (int x = 0; x < SW; x++) {
                const int at = y * ((SW + 31) / 32 * 4) + x / 8, bit = 0x80 >> (x & 7);
                want[y * SW + x] = !(inkp[at] & bit) ? px_ink : !(boxp[at] & bit) ? px_back : px_under;
            }
        for (int i = 0; i < SURFACES; i++) {
            const int wide = i ? SW : GetSystemMetrics(SM_CXSCREEN) < SW ? GetSystemMetrics(SM_CXSCREEN) : SW;
            draw(dc[i], f[c.font], cut, c.ink, c.back, under, c.opaque);
            BitBlt(all, 0, 0, SW, SH, dc[i], 0, 0, SRCCOPY);
            GdiFlush();
            for (int y = 0; y < SH; y++)
                for (int x = 0; x < wide; x++)
                    if ((got[y * SW + x] & 0xFFFFFF) != want[y * SW + x]) {
                        wsprintfA(msg, "text on surface %d, case %d: (%d,%d) is %06x, not %06x", i, k, x, y,
                                  got[y * SW + x] & 0xFFFFFF, want[y * SW + x]);
                        fail(299, msg);
                        y = SH;
                        break;
                    }
        }
        DeleteObject(cut);
        DeleteObject(more);
    }
    for (int i = 0; i < FONTS; i++)
        DeleteObject(f[i]);
    HDC mem[] = { dc[1], dc[2], dc[3], dc[4], ink, box, all };
    for (int i = 0; i < 7; i++) {
        HBITMAP b = GetCurrentObject(mem[i], OBJ_BITMAP);
        DeleteDC(mem[i]);
        DeleteObject(b);
    }
    VirtualFree(want, 0, MEM_RELEASE);
    ReleaseDC(w, dc[0]);
    DestroyWindow(w);
}

static void run(void)
{
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && c[1] == 'T') {
            test_strings(100);
            note("PASS");
            return;
        }
    Sleep(3000);            /* the desktop has drawn itself */
    test_strings(600);
}
ALONE_MAIN("STRINGS", run())
