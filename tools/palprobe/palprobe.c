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
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static HWND win;
static char line[400];
static IDirectDraw *dd;
static IDirectDrawSurface *prim;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    OutputDebugStringA(s);
    OutputDebugStringA("\n");
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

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

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int t = 0, dmode = 0, bmode = 0;
    for (const char *p = cmd; *p; p++) {
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 't')
            t = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'd')
            dmode = 1;
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 'b')
            bmode = 1;
    }
    if (!t) {
        log_file = CreateFileA("C:\\PALPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("PALPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "palprobe";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "palprobe", "PALPROBE", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                          wc.hInstance, NULL);
    pump();
    if (dmode || bmode) {
        if (dmode)
            desktop_matching();
        if (bmode)
            desktop_bitmaps();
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
