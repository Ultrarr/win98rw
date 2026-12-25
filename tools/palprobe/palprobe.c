/* PALPROBE.EXE - GDI's colours while DirectDraw holds an 8-bit palette,
 * Windows 98 and win98rw: the system palette GetSystemPaletteEntries
 * reports, GetNearestColor and GetNearestPaletteIndex on the screen,
 * and the index GDI writes into the primary for a solid brush (read
 * back through Lock) and what GetPixel returns for it. Measured on the
 * desktop, in exclusive mode at 640x480x8 with a DirectDraw palette of
 * distinct colours on the primary, in exclusive mode without a
 * DirectDraw palette after a program realizes its own GDI palette
 * (MechWarrior 2's menus), in normal mode with a DirectDraw palette
 * (Fallout), and on the desktop afterwards. The log goes to
 * C:\PALPROBE.LOG (appended) and the debugger output, or the debugger
 * output alone with /T.
 * /D instead measures colour matching on the 8-bit desktop: for a grid of
 * RGB colours the 8x8 pattern a solid brush fills (each pixel as the
 * static colour GetPixel returns: a-j entries 0-9, k-t entries 246-255,
 * ? another), GetNearestColor and SetPixel, and the same with
 * PALETTERGB, PALETTEINDEX and a realized logical palette.
 * /B measures how bitmaps take the screen's colours there: a 216x216
 * picture of 729 RGB colours in 8x8 blocks drawn with StretchDIBits (24
 * and 8 bits per pixel), SetDIBitsToDevice, BitBlt from a DIB section and
 * from CreateDIBitmap, and StretchDIBits with a realized logical palette;
 * each block's pattern as for /D, a ? followed by the entry when it is
 * not a static colour.
 * /R measures where RealizePalette puts the entries of logical palettes
 * of up to 256 colours, with the static colours in several places, with
 * repeated colours and with PC_NOCOLLAPSE and PC_RESERVED: for each
 * palette the screen index PALETTEINDEX(i) gives (runs "i-j>index"), and
 * the system palette's entries by logical entry ("index-index=i", x for
 * none). Then what RealizePalette returns when it is called again, the
 * places after SetSystemPaletteUse(SYSPAL_NOSTATIC), and which entries
 * AnimatePalette changes.
 * /W measures what a palette on the 8-bit desktop means to other windows:
 * which of them hear of WM_QUERYNEWPALETTE, WM_PALETTEISCHANGING and
 * WM_PALETTECHANGED (from which window, during the call or later) when a
 * window realizes one in the foreground, behind another window and with
 * bForceBackground, and on activation; one of them belongs to a second
 * process. And which entries PALETTERGB colours take in brushes, pens,
 * SetPixel and GetNearestColor with a palette of 56 near blues
 * (InstallShield 5's gradient).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>
#include "../../tests/lib/probe.h"

static HWND win;
static char line[400];
static IDirectDraw *dd;
static IDirectDrawSurface *prim;

/* DirectDraw palette entry k: a colour no other entry has */
static COLORREF colour(int k)
{
    return RGB((k * 37) & 255, (k * 91 + 17) & 255, (k * 53 + 101) & 255);
}

static unsigned long rgb(const PALETTEENTRY *e) { return (unsigned long)RGB(e->peRed, e->peGreen, e->peBlue); }

/* GetSystemPaletteEntries at a few indices, and a checksum of all 256 */
static void syspal(const char *where)
{
    PALETTEENTRY e[256];
    memset(e, 0, sizeof e);
    HDC dc = GetDC(NULL);
    UINT n = GetSystemPaletteEntries(dc, 0, 256, e);
    int use = GetSystemPaletteUse(dc);
    int raster = GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE;
    ReleaseDC(NULL, dc);
    unsigned long sum = 0;
    for (int i = 0; i < 256; i++)
        sum = sum * 31 + rgb(&e[i]);
    wsprintfA(line, "PALPROBE: %s: system palette %u entries, use %d, RC_PALETTE %d, sum %08lx; "
              "0 %06lx 7 %06lx 8 %06lx 9 %06lx 10 %06lx 100 %06lx 245 %06lx 246 %06lx 248 %06lx 255 %06lx",
              where, n, use, raster ? 1 : 0, sum, rgb(&e[0]), rgb(&e[7]), rgb(&e[8]), rgb(&e[9]), rgb(&e[10]),
              rgb(&e[100]), rgb(&e[245]), rgb(&e[246]), rgb(&e[248]), rgb(&e[255]));
    note(line);
}

/* the index a solid brush of c writes into the primary at x,y */
static void brush(const char *where, const char *what, COLORREF c, int x, int y)
{
    HDC dc = GetDC(NULL);
    COLORREF nc = GetNearestColor(dc, c);
    HBRUSH b = CreateSolidBrush(c);
    RECT r = { x, y, x + 8, y + 8 };
    FillRect(dc, &r, b);
    DeleteObject(b);
    GdiFlush();
    COLORREF px = GetPixel(dc, x + 4, y + 4);
    ReleaseDC(NULL, dc);
    int idx = -1;
    HRESULT hr = DDERR_GENERIC;
    if (prim) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        hr = IDirectDrawSurface_Lock(prim, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
        if (!hr) {
            idx = ((BYTE *)d.lpSurface)[(y + 4) * d.lPitch + x + 4];
            IDirectDrawSurface_Unlock(prim, NULL);
        }
    }
    wsprintfA(line, "PALPROBE: %s: brush %s %06lx: nearest %06lx, written index %d (%08lx), GetPixel %06lx", where, what,
              (unsigned long)c, (unsigned long)nc, idx, (unsigned long)hr, (unsigned long)(px & 0xFFFFFF));
    note(line);
}

static void brushes(const char *where)
{
    brush(where, "3D light", RGB(192, 192, 192), 0, 0);
    brush(where, "white", RGB(255, 255, 255), 16, 0);
    brush(where, "DD entry 100", colour(100), 32, 0);
    brush(where, "DD entry 200", colour(200), 48, 0);
    brush(where, "PALETTEINDEX(100)", PALETTEINDEX(100), 64, 0);
    brush(where, "PALETTEINDEX(7)", PALETTEINDEX(7), 80, 0);
}

static IDirectDrawPalette *dd_palette(void)
{
    PALETTEENTRY pe[256];
    for (int i = 0; i < 256; i++) {
        COLORREF k = colour(i);
        pe[i].peRed = GetRValue(k);
        pe[i].peGreen = GetGValue(k);
        pe[i].peBlue = GetBValue(k);
        pe[i].peFlags = 0;
    }
    IDirectDrawPalette *pal = NULL;
    IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pe, &pal, NULL);
    return pal;
}

static void make_primary(void)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    prim = NULL;
    IDirectDraw_CreateSurface(dd, &d, &prim, NULL);
}

static void done_primary(void)
{
    if (prim)
        IDirectDrawSurface_Release(prim);
    prim = NULL;
}

/* /D: colour matching on the 8-bit desktop */
static PALETTEENTRY sp_e[256];

static char static_of(COLORREF c)
{
    for (int k = 0; k < 20; k++) {
        int i = k < 10 ? k : 236 + k;
        if (RGB(sp_e[i].peRed, sp_e[i].peGreen, sp_e[i].peBlue) == (c & 0xFFFFFF))
            return (char)('a' + k);
    }
    return '?';
}

static int index_of(COLORREF c)
{
    for (int i = 0; i < 256; i++)
        if (RGB(sp_e[i].peRed, sp_e[i].peGreen, sp_e[i].peBlue) == (c & 0xFFFFFF))
            return i;
    return -1;
}

/* the 8x8 pattern of a brush of c filled at x,y (brush origin 0,0) */
static void pattern(HDC dc, const char *what, COLORREF c, int x, int y)
{
    char pat[65];
    HBRUSH b = CreateSolidBrush(c);
    RECT r = { x, y, x + 8, y + 8 };
    FillRect(dc, &r, b);
    DeleteObject(b);
    GdiFlush();
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++)
            pat[j * 8 + i] = static_of(GetPixel(dc, x + i, y + j));
    pat[64] = 0;
    COLORREF nc = GetNearestColor(dc, c);
    COLORREF sp = SetPixel(dc, x + 9, y, c);
    COLORREF gp = GetPixel(dc, x + 9, y);
    wsprintfA(line, "D %s %08lx at %d,%d: nearest %06lx (%d) setpixel %06lx get %06lx (%d) %s", what,
              (unsigned long)c, x, y, (unsigned long)(nc & 0xFFFFFF), index_of(nc), (unsigned long)(sp & 0xFFFFFF),
              (unsigned long)(gp & 0xFFFFFF), index_of(gp), pat);
    note(line);
}

static void desktop_matching(void)
{
    HDC dc = GetDC(win);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    wsprintfA(line, "D bits %d, statics:", GetDeviceCaps(dc, BITSPIXEL));
    for (int k = 0; k < 20; k++) {
        int i = k < 10 ? k : 236 + k;
        wsprintfA(line + lstrlenA(line), " %06lx", rgb(&sp_e[i]));
    }
    note(line);
    static const int lv[9] = { 0, 32, 64, 96, 128, 160, 192, 224, 255 };
    for (int r = 0; r < 9; r++)
        for (int g = 0; g < 9; g++)
            for (int b = 0; b < 9; b++)
                pattern(dc, "rgb", RGB(lv[r], lv[g], lv[b]), 0, 0);
    for (int v = 0; v < 256; v += 8) {
        pattern(dc, "grey", RGB(v, v, v), 0, 0);
        pattern(dc, "red", RGB(v, 0, 0), 0, 0);
        pattern(dc, "blue", RGB(0, 0, v), 0, 0);
    }
    /* brush alignment: the same colours away from the origin */
    pattern(dc, "rgb", RGB(96, 160, 32), 3, 5);
    pattern(dc, "rgb", RGB(96, 160, 32), 16, 8);
    pattern(dc, "grey", RGB(100, 100, 100), 3, 5);
    pattern(dc, "rgb", 0x00e829cd, 0, 0);
    pattern(dc, "rgb", 0x00749d19, 0, 0);
    /* PALETTERGB and PALETTEINDEX with the default palette */
    pattern(dc, "palrgb", 0x02000000 | RGB(96, 160, 32), 0, 0);
    pattern(dc, "palrgb", 0x02000000 | RGB(100, 100, 100), 0, 0);
    static const int pi[] = { 0, 7, 9, 10, 11, 15, 19, 20, 21, 100, 245, 246, 255 };
    for (int i = 0; i < (int)(sizeof pi / sizeof pi[0]); i++)
        pattern(dc, "palindex", PALETTEINDEX(pi[i]), 0, 0);
    /* a realized logical palette in the DC */
    struct { WORD v, n; PALETTEENTRY e[64]; } lp;
    lp.v = 0x300;
    lp.n = 64;
    for (int i = 0; i < 64; i++) {
        COLORREF k = colour(i);
        lp.e[i].peRed = GetRValue(k);
        lp.e[i].peGreen = GetGValue(k);
        lp.e[i].peBlue = GetBValue(k);
        lp.e[i].peFlags = 0;
    }
    HPALETTE hp = CreatePalette((LOGPALETTE *)&lp);
    HPALETTE old = SelectPalette(dc, hp, FALSE);
    UINT n = RealizePalette(dc);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    wsprintfA(line, "D realized %u: entry 0 %06lx at system %d", n, (unsigned long)colour(0), index_of(colour(0)));
    note(line);
    pattern(dc, "own rgb", colour(5), 0, 0);
    pattern(dc, "own palrgb", 0x02000000 | colour(5), 0, 0);
    pattern(dc, "own palindex", PALETTEINDEX(5), 0, 0);
    pattern(dc, "own palindex", PALETTEINDEX(70), 0, 0);
    pattern(dc, "own rgb", RGB(96, 160, 32), 0, 0);
    pattern(dc, "own palrgb", 0x02000000 | RGB(96, 160, 32), 0, 0);
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    DeleteObject(hp);
    ReleaseDC(win, dc);
}

/* /B: bitmaps on the 8-bit desktop */
#define BW 216
static BYTE *bits24;

static void bitmap_colours(void)
{
    static const int lv[9] = { 0, 32, 64, 96, 128, 160, 192, 224, 255 };
    for (int k = 0; k < 729; k++) {
        int bx = k % 27, by = k / 27;
        BYTE r = (BYTE)lv[k / 81], g = (BYTE)lv[k / 9 % 9], b = (BYTE)lv[k % 9];
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                BYTE *p = bits24 + (by * 8 + y) * BW * 3 + (bx * 8 + x) * 3;
                p[0] = b; p[1] = g; p[2] = r;
            }
    }
}

static void read_blocks(HDC dc, const char *what)
{
    char pat[200];
    for (int k = 0; k < 729; k++) {
        int bx = k % 27, by = k / 27, n = 0, other = -1;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                COLORREF c = GetPixel(dc, bx * 8 + x, by * 8 + y);
                char ch = static_of(c);
                if (ch == '?' && other < 0)
                    other = index_of(c);
                pat[n++] = ch;
            }
        pat[n] = 0;
        BYTE *p = bits24 + by * 8 * BW * 3 + bx * 8 * 3;
        COLORREF want = RGB(p[2], p[1], p[0]);
        COLORREF got = GetPixel(dc, bx * 8, by * 8);
        wsprintfA(line, "B %s %06lx: first %06lx (%d) %s", what, (unsigned long)want, (unsigned long)(got & 0xFFFFFF),
                  index_of(got), pat);
        note(line);
    }
}

static void clear(HDC dc)
{
    RECT r = { 0, 0, BW + 8, BW + 8 };
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
}

static void desktop_bitmaps(void)
{
    HDC dc = GetDC(win);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    wsprintfA(line, "B bits %d, stretch mode %d", GetDeviceCaps(dc, BITSPIXEL), GetStretchBltMode(dc));
    note(line);
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = BW;
    bi.h.biHeight = -BW;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 24;
    void *dsbits = NULL;
    HBITMAP ds = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &dsbits, NULL, 0);
    if (!ds || !dsbits) {
        note("B no DIB section");
        ReleaseDC(win, dc);
        return;
    }
    bits24 = dsbits;
    bitmap_colours();
    GdiFlush();

    clear(dc);
    StretchDIBits(dc, 0, 0, BW, BW, 0, 0, BW, BW, bits24, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    read_blocks(dc, "stretch24");

    clear(dc);
    SetDIBitsToDevice(dc, 0, 0, BW, BW, 0, 0, 0, BW, bits24, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    read_blocks(dc, "setdib24");

    HDC mdc = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mdc, ds);
    clear(dc);
    BitBlt(dc, 0, 0, BW, BW, mdc, 0, 0, SRCCOPY);
    read_blocks(dc, "bitblt-dibsection");
    SelectObject(mdc, old);

    HBITMAP ddb = CreateDIBitmap(dc, &bi.h, CBM_INIT, bits24, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    old = SelectObject(mdc, ddb);
    clear(dc);
    BitBlt(dc, 0, 0, BW, BW, mdc, 0, 0, SRCCOPY);
    read_blocks(dc, "bitblt-ddb");
    SelectObject(mdc, old);
    DeleteObject(ddb);
    DeleteDC(mdc);

    /* 8 bits per pixel with a colour table of the same 729 colours' first 256 */
    static BYTE b8[BW * BW];
    for (int y = 0; y < BW; y++)
        for (int x = 0; x < BW; x++) {
            int k = (y / 8) * 27 + x / 8;
            b8[y * BW + x] = (BYTE)(k & 255);
        }
    for (int i = 0; i < 256; i++) {
        BYTE *p = bits24 + (i / 27) * 8 * BW * 3 + (i % 27) * 8 * 3;
        bi.c[i].rgbBlue = p[0]; bi.c[i].rgbGreen = p[1]; bi.c[i].rgbRed = p[2];
    }
    bi.h.biBitCount = 8;
    bi.h.biClrUsed = 256;
    clear(dc);
    StretchDIBits(dc, 0, 0, BW, BW, 0, 0, BW, BW, b8, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    read_blocks(dc, "stretch8");   /* blocks 256 on repeat the first 256 colours */
    bi.h.biBitCount = 24;
    bi.h.biClrUsed = 0;

    /* a realized 64-colour logical palette */
    struct { WORD v, n; PALETTEENTRY e[64]; } lp;
    lp.v = 0x300;
    lp.n = 64;
    for (int i = 0; i < 64; i++) {
        COLORREF k = colour(i);
        lp.e[i].peRed = GetRValue(k);
        lp.e[i].peGreen = GetGValue(k);
        lp.e[i].peBlue = GetBValue(k);
        lp.e[i].peFlags = 0;
    }
    HPALETTE hp = CreatePalette((LOGPALETTE *)&lp);
    HPALETTE op = SelectPalette(dc, hp, FALSE);
    RealizePalette(dc);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    clear(dc);
    StretchDIBits(dc, 0, 0, BW, BW, 0, 0, BW, BW, bits24, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    read_blocks(dc, "own-stretch24");
    SelectPalette(dc, op, FALSE);
    RealizePalette(dc);
    DeleteObject(hp);
    DeleteObject(ds);
    ReleaseDC(win, dc);
}

/* /R: where RealizePalette puts each entry */
struct logpal { WORD v, n; PALETTEENTRY e[256]; };
static struct logpal rp;
static char text[4000];
static BOOL background;         /* realize(): SelectPalette with bForceBackground */

static void set_entry(int i, COLORREF c, BYTE flags)
{
    rp.e[i].peRed = GetRValue(c);
    rp.e[i].peGreen = GetGValue(c);
    rp.e[i].peBlue = GetBValue(c);
    rp.e[i].peFlags = flags;
}

static COLORREF static_colour(int k)
{
    PALETTEENTRY *e = &sp_e[k < 10 ? k : 236 + k];
    return RGB(e->peRed, e->peGreen, e->peBlue);
}

static void realize(const char *what, int n)
{
    HDC dc = GetDC(win);
    rp.v = 0x300;
    rp.n = (WORD)n;
    HPALETTE hp = CreatePalette((LOGPALETTE *)&rp), old = SelectPalette(dc, hp, background);
    UINT r = RealizePalette(dc), again = RealizePalette(dc);
    static BYTE px[260];
    static BYTE at[256];
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, 256, 1);
    HGDIOBJ ob = SelectObject(m, bm);
    SelectPalette(m, hp, background);
    RealizePalette(m);
    for (int i = 0; i < n; i++)
        SetPixel(m, i, 0, PALETTEINDEX(i));
    GdiFlush();
    GetBitmapBits(bm, 256, px);
    for (int i = 0; i < n; i++)
        at[i] = px[i];
    char *p = text;
    p += wsprintfA(p, "R %s: %u entries, realized %u then %u; to", what, n, r, again);
    for (int i = 0, j; i < n; i = j + 1) {
        for (j = i; j + 1 < n && at[j + 1] == at[j] + 1; j++)
            ;
        p += j > i ? wsprintfA(p, " %d-%d>%d", i, j, at[i]) : wsprintfA(p, " %d>%d", i, at[i]);
        if (p > text + sizeof text - 40)
            break;
    }
    note(text);
    PALETTEENTRY e[256];
    GetSystemPaletteEntries(dc, 0, 256, e);
    int from[256];
    for (int i = 0; i < 256; i++) {
        from[i] = -1;
        for (int k = 0; k < n && from[i] < 0; k++)
            if (rgb(&rp.e[k]) == rgb(&e[i]))
                from[i] = k;
    }
    p = text;
    p += wsprintfA(p, "R %s: system", what);
    for (int i = 0, j; i < 256; i = j + 1) {
        for (j = i; j + 1 < 256 && from[j + 1] == (from[j] < 0 ? -1 : from[j] + 1); j++)
            ;
        p += from[i] < 0 ? wsprintfA(p, " %d-%d=x", i, j) : wsprintfA(p, " %d-%d=%d", i, j, from[i]);
        if (p > text + sizeof text - 40)
            break;
    }
    note(text);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    ReleaseDC(win, dc);
    DeleteObject(hp);
}

static void realized_places(void)
{
    HDC dc = GetDC(win);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    ReleaseDC(win, dc);
    int i;
#define ALL(expr) for (i = 0; i < 256; i++) set_entry(i, expr, 0)
#define IDENT (i < 10 ? static_colour(i) : i >= 246 ? static_colour(i - 236) : colour(i))
    ALL(IDENT);
    realize("identity", 256);
    ALL(IDENT);
    for (i = 10; i < 246; i++)
        rp.e[i].peFlags = PC_NOCOLLAPSE;
    realize("identity nocollapse", 256);
    ALL(colour(i));
    realize("256 colours", 256);
    realize("236 colours", 236);
    realize("64 colours", 64);
    ALL(i >= 100 && i < 120 ? static_colour(i - 100) : colour(i));
    realize("statics at 100", 256);
    ALL(colour(i % 128));
    realize("each colour twice", 256);
    ALL(colour(i % 128));
    for (i = 0; i < 256; i++)
        rp.e[i].peFlags = PC_NOCOLLAPSE;
    realize("twice nocollapse", 256);
    ALL(IDENT);
    for (i = 0; i < 256; i++)
        rp.e[i].peFlags = PC_NOCOLLAPSE;
    realize("statics nocollapse", 256);
    ALL(IDENT);
    for (i = 0; i < 256; i++)
        rp.e[i].peFlags = PC_RESERVED;
    realize("all reserved", 256);
    ALL(i & 1 ? RGB(0, 0, 0) : colour(i));
    realize("black every second", 256);
    ALL(i < 10 ? RGB(0, 0, 0) : colour(i));
    realize("black first ten", 256);

    /* what RealizePalette returns */
    dc = GetDC(win);
    rp.n = 256;
    ALL(colour(i));
    HPALETTE a = CreatePalette((LOGPALETTE *)&rp);
    ALL(colour(255 - i));
    HPALETTE b = CreatePalette((LOGPALETTE *)&rp), old = SelectPalette(dc, a, FALSE);
    UINT r[9];
    r[0] = RealizePalette(dc);
    SelectPalette(dc, old, FALSE);
    r[1] = RealizePalette(dc);
    SelectPalette(dc, a, FALSE);
    r[2] = RealizePalette(dc);
    SelectPalette(dc, b, FALSE);
    r[3] = RealizePalette(dc);
    SelectPalette(dc, a, FALSE);
    r[4] = RealizePalette(dc);
    PALETTEENTRY e[256];
    GetSystemPaletteEntries(dc, 0, 256, e);
    wsprintfA(line, "R after the first again: system 10 %06lx, first %06lx, another %06lx", rgb(&e[10]),
              (unsigned long)colour(0), (unsigned long)colour(255));
    note(line);
    SetPaletteEntries(a, 30, 2, &rp.e[7]);
    r[5] = RealizePalette(dc);
    HDC dc2 = GetDC(win);
    SelectPalette(dc2, a, FALSE);
    r[6] = RealizePalette(dc2);
    SelectPalette(dc2, old, FALSE);
    ReleaseDC(win, dc2);
    UnrealizeObject(a);
    r[7] = RealizePalette(dc);
    SelectPalette(dc, a, TRUE);
    r[8] = RealizePalette(dc);
    wsprintfA(line, "R returns: first %u, default %u, again %u, another %u, first again %u, two entries set %u, "
              "another DC %u, unrealized %u, background %u", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8]);
    note(line);
    SelectPalette(dc, old, FALSE);
    DeleteObject(a);
    DeleteObject(b);

    /* AnimatePalette on entries 15 to 34, of which 20 to 29 are PC_RESERVED */
    ALL(IDENT);
    for (i = 20; i < 30; i++)
        rp.e[i].peFlags = PC_RESERVED;
    a = CreatePalette((LOGPALETTE *)&rp);
    SelectPalette(dc, a, FALSE);
    RealizePalette(dc);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    ALL(RGB(i, 1, 2));
    BOOL ok = AnimatePalette(a, 15, 20, &rp.e[15]);
    GetSystemPaletteEntries(dc, 0, 256, e);
    char *p = text;
    p += wsprintfA(p, "R AnimatePalette %d: system entries changed", ok);
    for (i = 0; i < 256; i++)
        if (rgb(&e[i]) != rgb(&sp_e[i]))
            p += wsprintfA(p, " %d", i);
    p += wsprintfA(p, "; palette entries now");
    GetPaletteEntries(a, 15, 20, e);
    for (i = 0; i < 20; i++)
        p += wsprintfA(p, " %06lx", rgb(&e[i]));
    note(text);
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    DeleteObject(a);

    /* a palette selected for the background, while another one or a part
     * of one is there in the foreground */
    static const struct { const char *front, *back; int nf, nb; BYTE flags; COLORREF c; } bgt[] = {
        { "front 256", "background black nocollapse", 256, 256, PC_NOCOLLAPSE, 0 },
        { "front 64", "background 256 after 64", 64, 256, 0, 1 },
        { "front 64", "background black nocollapse after 64", 64, 256, PC_NOCOLLAPSE, 0 },
        { "front 64", "background reserved after 64", 64, 40, PC_RESERVED, 1 },
        { NULL, "background twice", 0, 256, 0, 2 },
    };
    for (unsigned k = 0; k < sizeof bgt / sizeof bgt[0]; k++) {
        HPALETTE fp = NULL;
        SetSystemPaletteUse(dc, SYSPAL_NOSTATIC);       /* both ways: no foreground palette left */
        SetSystemPaletteUse(dc, SYSPAL_STATIC);
        if (bgt[k].front) {
            ALL(colour(i));
            rp.n = (WORD)bgt[k].nf;
            fp = CreatePalette((LOGPALETTE *)&rp);
            SelectPalette(dc, fp, FALSE);
            wsprintfA(line, "R %s: %u", bgt[k].front, RealizePalette(dc));
            note(line);
        }
        for (i = 0; i < 256; i++)
            set_entry(i, bgt[k].c == 0 ? 0 : bgt[k].c == 1 ? colour(255 - i) : colour(i % 100), bgt[k].flags);
        background = TRUE;
        realize(bgt[k].back, bgt[k].nb);
        background = FALSE;
        SelectPalette(dc, old, FALSE);
        if (fp)
            DeleteObject(fp);
    }

    SetSystemPaletteUse(dc, SYSPAL_NOSTATIC);
    GetSystemPaletteEntries(dc, 0, 256, sp_e);
    wsprintfA(line, "R no static colours: use %u", GetSystemPaletteUse(dc));
    note(line);
    ALL(colour(i));
    realize("nostatic, 256 colours", 256);
    ALL(i & 1 ? RGB(0, 0, 0) : colour(i));
    rp.e[0].peFlags = 0;
    realize("nostatic, black every second", 256);
    ALL(i == 0 ? RGB(0, 0, 0) : i == 255 ? RGB(255, 255, 255) : colour(i));
    realize("nostatic, black and white at the ends", 256);
    syspal("nostatic, realized");
    SetSystemPaletteUse(dc, SYSPAL_STATIC);
    syspal("static again");
    RealizePalette(dc);
    syspal("static again, default realized");
    ReleaseDC(win, dc);
}

/* /W: what other windows hear of a palette, and near colours */
static HWND wins[8];
static const char *const win_names[8] = { "A", "B", "child of A", "owned by A", "hidden", "disabled", "tool", "minimized" };
static int inside, silent;

static const char *name_of(HWND h)
{
    static char other[2][40];
    static int k;
    for (int i = 0; i < 8; i++)
        if (h && wins[i] == h)
            return win_names[i];
    char *o = other[k ^= 1], cls[20] = "";
    if (!h)
        return "0";
    GetClassNameA(h, cls, sizeof cls);
    wsprintfA(o, "other (%s)", cls);
    return o;
}

static LRESULT CALLBACK hear(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r = DefWindowProcA(h, m, w, l);
    if (!silent && (m == WM_QUERYNEWPALETTE || m == WM_PALETTEISCHANGING || m == WM_PALETTECHANGED)) {
        char s[200];
        wsprintfA(s, "W   %s hears %s from %s, %s, default gives %ld", name_of(h),
                  m == WM_QUERYNEWPALETTE ? "QUERYNEWPALETTE" : m == WM_PALETTECHANGED ? "PALETTECHANGED" : "PALETTEISCHANGING",
                  m == WM_QUERYNEWPALETTE ? "-" : name_of((HWND)w), inside ? "during the call" : "later", (long)r);
        note(s);
    }
    return r;
}

static void turns(int ms)
{
    MSG m;
    DWORD t = GetTickCount();
    while (GetTickCount() - t < (DWORD)ms) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(10);
    }
}

/* 256 entries: 56 blues at 189 and up between static colours (kind 0), or
 * reds (1), or the blues' colours elsewhere (2) */
static HPALETTE ramp(int kind)
{
    rp.v = 0x300;
    rp.n = 256;
    for (int i = 0; i < 256; i++) {
        int k = i - 189;
        COLORREF c = i < 10 || i >= 246 ? static_colour(i < 10 ? i : i - 236) : RGB(0, 0, 0);
        if (kind == 1 && i >= 10 && i < 246)
            c = RGB(i, 3, 5);
        if (kind == 2 && i >= 10 && i < 66)
            c = RGB(0, 0, (i - 10) * 255 / 55);
        if (kind == 0 && k >= 0 && k < 56)
            c = RGB(0, 0, k * 255 / 55);
        set_entry(i, c, i < 10 || i >= 246 ? 0 : PC_NOCOLLAPSE);
    }
    return CreatePalette((LOGPALETTE *)&rp);
}

static void realize_in(const char *what, HWND h, HPALETTE p, BOOL bg)
{
    char s[200];
    PALETTEENTRY e[256];
    HDC dc = GetDC(h);
    HPALETTE o = SelectPalette(dc, p, bg);
    wsprintfA(s, "W %s: %s realizes", what, name_of(h));
    note(s);
    inside = 1;
    UINT n = RealizePalette(dc);
    inside = 0;
    SetPixel(dc, 1, 1, PALETTEINDEX(200));
    SetPixel(dc, 2, 1, 0x02000000 | RGB(0, 0, 200));
    GetSystemPaletteEntries(dc, 0, 256, e);
    wsprintfA(s, "W   returned %u; system 10 %06lx 100 %06lx 200 %06lx; index 200 shows %06lx, 200 blue %06lx", n, rgb(&e[10]),
              rgb(&e[100]), rgb(&e[200]), (unsigned long)GetPixel(dc, 1, 1), (unsigned long)GetPixel(dc, 2, 1));
    note(s);
    SelectPalette(dc, o, TRUE);
    ReleaseDC(h, dc);
    turns(300);
}

static void front(HWND h)
{
    char s[80];
    wsprintfA(s, "W %s is activated", name_of(h));
    note(s);
    inside = 1;
    SetForegroundWindow(h);
    inside = 0;
    turns(400);
}

/* the entry (0 to 55) of a blue of ramp(0) that is on the screen */
static int blue_of(COLORREF c)
{
    for (int k = 0; k < 56; k++)
        if ((c & 0xFFFFFF) == RGB(0, 0, k * 255 / 55))
            return k;
    return -1;
}

static void near_blues(HPALETTE hp)
{
    static const char *const how[] = { "brush", "pen", "SetPixel", "nearest", "text", "brush + 2" };
    HDC dc = GetDC(wins[0]);
    HPALETTE o = SelectPalette(dc, hp, FALSE);
    RealizePalette(dc);
    for (int m = 0; m < 6; m++) {
        char s[400], *p = s + wsprintfA(s, "W blues, %s:", how[m]);
        for (int k = 0; k < 56; k++) {
            int v = k * 255 / 55 + (m == 5 && k < 55 ? 2 : 0);
            COLORREF c = 0x02000000 | RGB(0, 0, v), got = 0;
            RECT r = { 20, 20, 28, 28 };
            HGDIOBJ b, was;
            switch (m) {
            case 0: case 5:
                b = CreateSolidBrush(c);
                FillRect(dc, &r, b);
                DeleteObject(b);
                got = GetPixel(dc, 22, 23);
                break;
            case 1:
                was = SelectObject(dc, b = CreatePen(PS_SOLID, 1, c));
                MoveToEx(dc, 20, 21, NULL);
                LineTo(dc, 28, 21);
                DeleteObject(SelectObject(dc, was));
                got = GetPixel(dc, 22, 21);
                break;
            case 2: SetPixel(dc, 22, 22, c); got = GetPixel(dc, 22, 22); break;
            case 3: got = GetNearestColor(dc, c); break;
            case 4:
                SetBkColor(dc, c);
                ExtTextOutA(dc, 20, 20, ETO_OPAQUE, &r, "", 0, NULL);
                got = GetPixel(dc, 22, 22);
                break;
            }
            p += wsprintfA(p, " %d", blue_of(got));
        }
        note(s);
    }
    SelectPalette(dc, o, TRUE);
    ReleaseDC(wins[0], dc);
}

static void other_windows(int child)
{
    static const DWORD style[8] = { WS_OVERLAPPEDWINDOW, WS_OVERLAPPEDWINDOW, WS_CHILD, WS_POPUP | WS_CAPTION,
                                    WS_OVERLAPPEDWINDOW, WS_OVERLAPPEDWINDOW | WS_DISABLED, WS_POPUP | WS_CAPTION, WS_OVERLAPPEDWINDOW | WS_MINIMIZE };
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = hear;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = child ? "palprobe2" : "palprobe1";
    RegisterClassA(&wc);
    if (child) {
        HWND h = CreateWindowExA(0, wc.lpszClassName, "palprobe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 420, 300, 150, 100, NULL, NULL, wc.hInstance, NULL);
        turns(25000);
        DestroyWindow(h);
        ExitProcess(0);
    }
    silent = 1;
    for (int i = 0; i < 8; i++)
        wins[i] = CreateWindowExA(i == 6 ? WS_EX_TOOLWINDOW : 0, wc.lpszClassName, win_names[i], style[i] | (i == 4 ? 0 : WS_VISIBLE),
                                  20 + 60 * (i % 4), 20 + 90 * (i / 4), 200, 120, i == 2 || i == 3 ? wins[0] : NULL, NULL, wc.hInstance, NULL);
    PROCESS_INFORMATION pi;
    STARTUPINFOA si = { sizeof si };
    char me[MAX_PATH + 10];
    GetModuleFileNameA(NULL, me, MAX_PATH);
    lstrcatA(me, " /T /X");
    CreateProcessA(NULL, me, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    turns(2000);
    SetForegroundWindow(wins[0]);
    turns(500);
    silent = 0;
    wsprintfA(line, "W the foreground is %s", name_of(GetForegroundWindow()));
    note(line);
    HPALETTE blue = ramp(0), red = ramp(1), blue2 = ramp(2);
    realize_in("blue, first", wins[0], blue, FALSE);
    realize_in("blue again", wins[0], blue, FALSE);
    realize_in("equal colours elsewhere", wins[0], blue2, FALSE);
    realize_in("red behind A", wins[1], red, FALSE);
    realize_in("red behind A again", wins[1], red, FALSE);
    realize_in("red as background", wins[0], red, TRUE);
    realize_in("red", wins[0], red, FALSE);
    realize_in("blue behind A", wins[1], blue, FALSE);
    realize_in("blue in a child of A", wins[2], blue, FALSE);
    realize_in("red in a window owned by A", wins[3], red, FALSE);
    front(wins[1]);
    realize_in("blue in front", wins[1], blue, FALSE);
    front(wins[3]);
    realize_in("red in front, owned", wins[3], red, FALSE);
    realize_in("blue in its owner", wins[0], blue, FALSE);
    for (int i = 0; i < 4; i++) {       /* the screen's DC, with a known palette and new ones */
        static const char *const which[] = { "blue", "a new red", "a new blue", "the default palette" };
        HPALETTE fresh = i == 0 ? blue : i == 1 ? ramp(1) : i == 2 ? ramp(2) : (HPALETTE)GetStockObject(DEFAULT_PALETTE);
        HDC sdc = GetDC(i == 2 ? GetDesktopWindow() : NULL);
        HPALETTE o = SelectPalette(sdc, fresh, FALSE);
        PALETTEENTRY e[256];
        wsprintfA(line, "W the screen's DC realizes %s", which[i]);
        note(line);
        inside = 1;
        UINT n = RealizePalette(sdc);
        inside = 0;
        SetPixel(sdc, 600, 2, PALETTEINDEX(200));
        GetSystemPaletteEntries(sdc, 0, 256, e);
        wsprintfA(line, "W   returned %u; system 10 %06lx 100 %06lx 200 %06lx; index 200 shows %06lx", n, rgb(&e[10]), rgb(&e[100]),
                  rgb(&e[200]), (unsigned long)GetPixel(sdc, 600, 2));
        note(line);
        SelectPalette(sdc, o, TRUE);
        ReleaseDC(i == 2 ? GetDesktopWindow() : NULL, sdc);
        if (i == 1 || i == 2)
            DeleteObject(fresh);
        turns(300);
    }
    front(wins[0]);
    silent = 1;
    near_blues(blue);
    for (int i = 7; i >= 0; i--)
        DestroyWindow(wins[i]);
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int t = 0, dmode = 0, bmode = 0, rmode = 0, wmode = 0;
    for (const char *p = cmd; *p; p++) {
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 't')
            t = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'd')
            dmode = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'b')
            bmode = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'r')
            rmode = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'w')
            wmode = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'x')
            other_windows(1);
    }
    if (!t) {
        if (!log_open("PALPROBE", OPEN_ALWAYS))
            ExitProcess(2);
        Sleep(2500);
    }
    note("PALPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "palprobe";
    RegisterClassA(&wc);
    if (wmode) {
        other_windows(0);
        note("PALPROBE: done");
        ExitProcess(0);
    }
    win = CreateWindowExA(WS_EX_TOPMOST, "palprobe", "PALPROBE", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                          wc.hInstance, NULL);
    pump();
    if (dmode || bmode || rmode) {
        if (dmode)
            desktop_matching();
        if (bmode)
            desktop_bitmaps();
        if (rmode)
            realized_places();
        DestroyWindow(win);
        note("PALPROBE: done");
        ExitProcess(0);
    }
    syspal("desktop");
    brushes("desktop");
    HRESULT hr = DirectDrawCreate(NULL, &dd, NULL);
    if (hr) {
        wsprintfA(line, "PALPROBE: DirectDrawCreate %08lx", (unsigned long)hr);
        note(line);
        ExitProcess(1);
    }

    /* exclusive, a DirectDraw palette on the primary */
    HRESULT c = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    HRESULT m = IDirectDraw_SetDisplayMode(dd, 640, 480, 8);
    make_primary();
    IDirectDrawPalette *pal = dd_palette();
    HRESULT sp = prim && pal ? IDirectDrawSurface_SetPalette(prim, pal) : DDERR_GENERIC;
    wsprintfA(line, "PALPROBE: exclusive: cooperative %08lx, mode %08lx, primary %p, SetPalette %08lx", (unsigned long)c,
              (unsigned long)m, prim, (unsigned long)sp);
    note(line);
    pump();
    syspal("exclusive with DD palette");
    brushes("exclusive with DD palette");
    /* a change of DirectDraw palette entries meanwhile */
    PALETTEENTRY one = { 1, 2, 3, 0 };
    if (pal)
        IDirectDrawPalette_SetEntries(pal, 0, 100, 1, &one);
    syspal("exclusive after SetEntries(100)");
    /* a black GDI palette on that, for the background and then not */
    for (int bg = 1; bg >= 0; bg--) {
        rp.v = 0x300;
        rp.n = 256;
        for (int i = 0; i < 256; i++)
            set_entry(i, 0, PC_NOCOLLAPSE);
        HDC bdc = GetDC(win);
        HPALETTE bp = CreatePalette((LOGPALETTE *)&rp), bo = SelectPalette(bdc, bp, bg);
        wsprintfA(line, "PALPROBE: exclusive, black GDI palette, background %d: RealizePalette %u", bg, RealizePalette(bdc));
        note(line);
        syspal("exclusive, black GDI palette");
        SelectPalette(bdc, bo, TRUE);
        ReleaseDC(win, bdc);
        DeleteObject(bp);
    }
    if (pal)
        IDirectDrawPalette_Release(pal);
    pal = NULL;
    done_primary();

    /* exclusive, no DirectDraw palette: the program realizes a GDI palette */
    make_primary();
    struct { WORD v, n; PALETTEENTRY e[256]; } lp;
    lp.v = 0x300;
    lp.n = 256;
    for (int i = 0; i < 256; i++) {
        COLORREF k = colour(255 - i);
        lp.e[i].peRed = GetRValue(k);
        lp.e[i].peGreen = GetGValue(k);
        lp.e[i].peBlue = GetBValue(k);
        lp.e[i].peFlags = 0;
    }
    HPALETTE hp = CreatePalette((LOGPALETTE *)&lp);
    HDC wdc = GetDC(win);
    HPALETTE old = SelectPalette(wdc, hp, FALSE);
    UINT realized = RealizePalette(wdc);
    wsprintfA(line, "PALPROBE: exclusive without DD palette: RealizePalette %u", realized);
    note(line);
    syspal("exclusive with GDI palette");
    brushes("exclusive with GDI palette");
    SelectPalette(wdc, old, FALSE);
    RealizePalette(wdc);
    ReleaseDC(win, wdc);
    DeleteObject(hp);
    done_primary();
    IDirectDraw_RestoreDisplayMode(dd);

    /* normal mode on the 8-bit desktop with a DirectDraw palette */
    c = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    make_primary();
    pal = dd_palette();
    sp = prim && pal ? IDirectDrawSurface_SetPalette(prim, pal) : DDERR_GENERIC;
    wsprintfA(line, "PALPROBE: normal: cooperative %08lx, primary %p, SetPalette %08lx", (unsigned long)c, prim,
              (unsigned long)sp);
    note(line);
    pump();
    syspal("normal with DD palette");
    brushes("normal with DD palette");
    if (pal)
        IDirectDrawPalette_Release(pal);
    done_primary();
    IDirectDraw_Release(dd);
    dd = NULL;
    pump();
    syspal("desktop after");
    DestroyWindow(win);
    note("PALPROBE: done");
    ExitProcess(0);
}
