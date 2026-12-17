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

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int t = 0;
    for (const char *p = cmd; *p; p++)
        if ((*p == '/' || *p == '-') && (p[1] | 32) == 't')
            t = 1;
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
