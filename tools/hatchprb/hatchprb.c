/* HATCHPRB.EXE - what GDI draws with hatched brushes, on Windows 98 and
 * win98rw. Every case draws on a fresh 24x24 surface filled with green
 * and logs the result:
 *   HATCH <case> <crc32> <legend> [api results]
 * The legend gives the colour of each letter in the order they appear;
 * with /A the rows follow. The bitmaps' cases do not depend on the
 * screen; /S adds those on the screen and its compatible bitmaps. The
 * log goes to C:\HATCHPRB.LOG (appended, all of the above) and to port
 * E9h, the emulator's debug console; with /T to port E9h alone. With /C every line is
 * checked against hatchref.h, what Windows 98 SE logged (and for the
 * known differences what win98rw draws), ending "HATCHPRB: PASS" or
 * "HATCHPRB: FAIL" (docs/cleanroom/hatches.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define N 24
#define RED RGB(255, 0, 0)
#define BLUE RGB(0, 0, 255)
#define GREEN RGB(0, 255, 0)
#define ODD1 RGB(100, 50, 30)
#define ODD2 RGB(200, 180, 90)

#include "hatchref.h"

static HANDLE log_file;
static int all, check, same, known, bad;
static char line[900], extra[400], name_[80];
static const char *prefix;
static HDC dc;
static int ox, oy;                  /* where the 24x24 square is */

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
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static DWORD crc_add(DWORD c, BYTE b)
{
    c ^= b;
    for (int i = 0; i < 8; i++)
        c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
    return c;
}

static void begin(void)
{
    SetMapMode(dc, MM_TEXT);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetViewportOrgEx(dc, ox, oy, NULL);
    SetBrushOrgEx(dc, 0, 0, NULL);
    SetBkMode(dc, OPAQUE);
    SetBkColor(dc, BLUE);
    SetTextColor(dc, RGB(255, 255, 0));
    SetROP2(dc, R2_COPYPEN);
    SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH g = CreateSolidBrush(GREEN);
    HGDIOBJ old = SelectObject(dc, g);
    PatBlt(dc, 0, 0, N, N, PATCOPY);
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    (void)old;
    DeleteObject(g);
    extra[0] = 0;
}

static void report(const char *name)
{
    static char art[N][N + 1];
    COLORREF seen[26];
    int n = 0;
    SetMapMode(dc, MM_TEXT);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetViewportOrgEx(dc, ox, oy, NULL);
    DWORD c = 0xFFFFFFFF;
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            COLORREF v = GetPixel(dc, x, y);
            int i = 0;
            while (i < n && seen[i] != v)
                i++;
            if (i == n && n < 26)
                seen[n++] = v;
            art[y][x] = (char)('a' + (i < 26 ? i : 25));
            c = crc_add(c, (BYTE)art[y][x]);
        }
        art[y][N] = 0;
    }
    wsprintfA(name_, "%s-%s", prefix, name);
    wsprintfA(line, "HATCH %s %08lx", name_, ~c);
    for (int i = 0; i < n && i < 8; i++) {
        char t[16];
        wsprintfA(t, " %c=%06lx", 'a' + i, seen[i]);
        lstrcatA(line, t);
    }
    lstrcatA(line, extra);
    note(line);
    if (all)
        for (int y = 0; y < N; y++)
            note(art[y]);
    if (check) {
        for (unsigned i = 0; i < sizeof refs / sizeof refs[0]; i++) {
            if (!lstrcmpA(refs[i].se, line)) {
                same++;
                return;
            }
            if (refs[i].ours && !lstrcmpA(refs[i].ours, line)) {
                known++;
                return;
            }
        }
        bad++;
        note("HATCHPRB: the line above differs from Windows 98");
    }
}

static HGDIOBJ old_brush;
static void sel(HBRUSH b) { old_brush = SelectObject(dc, b); }
static void done(const char *name)
{
    HGDIOBJ b = SelectObject(dc, GetStockObject(WHITE_BRUSH));
    report(name);
    DeleteObject(b);
}

/* the six patterns, the background mode and colours */
static void patterns(void)
{
    char n[40];
    for (int h = 0; h < 6; h++)
        for (int m = TRANSPARENT; m <= OPAQUE; m++) {
            begin();
            SetBkMode(dc, m);
            sel(CreateHatchBrush(h, RED));
            PatBlt(dc, 0, 0, N, N, PATCOPY);
            wsprintfA(n, "h%d-%s", h, m == OPAQUE ? "opaque" : "transp");
            done(n);
        }
    begin();
    SetBkColor(dc, ODD2);
    sel(CreateHatchBrush(HS_BDIAGONAL, ODD1));
    PatBlt(dc, 0, 0, N, N, PATCOPY);
    done("odd-colours");
    begin();                                    /* a monochrome pattern takes them too */
    SetTextColor(dc, ODD1);
    SetBkColor(dc, ODD2);
    WORD rows[8] = { 0x7F, 0xBF, 0xDF, 0xEF, 0xFF, 0xFF, 0xFF, 0x0F };
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, rows);
    sel(CreatePatternBrush(bm));
    PatBlt(dc, 0, 0, N, N, PATCOPY);
    done("odd-mono");
    DeleteObject(bm);
    begin();
    SetTextColor(dc, ODD1);
    SetBkColor(dc, ODD2);
    SetBkMode(dc, TRANSPARENT);
    bm = CreateBitmap(8, 8, 1, 1, rows);
    sel(CreatePatternBrush(bm));
    Rectangle(dc, 0, 0, N + 1, N + 1);
    done("transp-mono");
    DeleteObject(bm);
    for (int h = 6; h < 12; h += 5) {
        begin();
        SetBkMode(dc, TRANSPARENT);
        sel(CreateHatchBrush(h, ODD1));
        PatBlt(dc, 0, 0, N, N, PATCOPY);
        wsprintfA(n, "past-%d", h);
        done(n);
    }
}

/* what is fixed when the brush is selected and what when it draws */
static void origins(void)
{
    char n[40];
    static const POINT o[] = { { 3, 5 }, { -1, -2 }, { 11, 9 } };
    for (int kind = 0; kind < 3; kind++) {      /* hatched, a monochrome pattern, a dithered colour */
        static const char *const k[] = { "hatch", "mono", "solid" };
        WORD rows[8] = { 0x7F, 0xBF, 0xDF, 0xEF, 0xFF, 0xFF, 0xFF, 0x0F };
        for (int i = 0; i < 6; i++) {
            HBITMAP bm = CreateBitmap(8, 8, 1, 1, rows);
            HBRUSH b = kind == 0 ? CreateHatchBrush(HS_FDIAGONAL, RED) : kind == 1 ? CreatePatternBrush(bm) : CreateSolidBrush(ODD1);
            DeleteObject(bm);
            begin();
            if (i < 3) {                        /* set, then selected */
                SetBrushOrgEx(dc, o[i].x, o[i].y, NULL);
                sel(b);
            } else if (i == 3) {                /* set after */
                sel(b);
                SetBrushOrgEx(dc, 3, 5, NULL);
            } else if (i == 4) {                /* drawn, then set, then drawn on */
                sel(b);
                PatBlt(dc, 0, 0, N, 4, PATCOPY);
                SetBrushOrgEx(dc, 3, 5, NULL);
            } else {                            /* and selected again */
                sel(b);
                PatBlt(dc, 0, 0, N, 4, PATCOPY);
                SelectObject(dc, GetStockObject(WHITE_BRUSH));
                UnrealizeObject(b);
                SetBrushOrgEx(dc, 3, 5, NULL);
                SelectObject(dc, b);
            }
            PatBlt(dc, 0, i > 3 ? 8 : 0, N, N, PATCOPY);
            wsprintfA(n, "%s-org%d", k[kind], i);
            done(n);
        }
    }
    begin();
    SetBrushOrgEx(dc, 3, 5, NULL);              /* the same brush selected again without another between */
    HBRUSH hb = CreateHatchBrush(HS_FDIAGONAL, RED);
    sel(hb);
    PatBlt(dc, 0, 0, N, 8, PATCOPY);
    SetBrushOrgEx(dc, 0, 0, NULL);
    SelectObject(dc, hb);
    PatBlt(dc, 0, 8, N, 8, PATCOPY);
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    SelectObject(dc, hb);
    PatBlt(dc, 0, 16, N, 8, PATCOPY);
    done("reselect");
    begin();
    SetBrushOrgEx(dc, 3, 5, NULL);
    sel(hb = CreateHatchBrush(HS_FDIAGONAL, RED));
    SetBrushOrgEx(dc, 0, 0, NULL);
    int saved = SaveDC(dc);
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    RestoreDC(dc, saved);
    PatBlt(dc, 0, 0, N, 8, PATCOPY);
    saved = SaveDC(dc);
    RestoreDC(dc, saved);
    PatBlt(dc, 0, 8, N, 8, PATCOPY);
    RECT fr = { 0, 16, N, N };
    FillRect(dc, &fr, hb);                      /* a brush that is not selected for it */
    done("saved");
    begin();
    SetBrushOrgEx(dc, 3, 5, NULL);
    fr.top = 0;
    hb = CreateHatchBrush(HS_FDIAGONAL, RED);
    FillRect(dc, &fr, hb);
    SetBrushOrgEx(dc, 1, 0, NULL);
    fr.top = 8;
    FillRect(dc, &fr, hb);
    HRGN rg = CreateRectRgn(0, 16, N, N);
    FillRgn(dc, rg, hb);
    DeleteObject(rg);
    DeleteObject(hb);
    report("unselected");
    begin();
    sel(CreateHatchBrush(HS_CROSS, RED));       /* colours and mode after the selection */
    PatBlt(dc, 0, 0, N, 8, PATCOPY);
    SetBkColor(dc, RGB(255, 0, 255));
    PatBlt(dc, 0, 8, N, 8, PATCOPY);
    SetBkMode(dc, TRANSPARENT);
    PatBlt(dc, 0, 16, N, 8, PATCOPY);
    done("late-bk");
    begin();
    sel(CreateHatchBrush(HS_FDIAGONAL, RED));
    SetViewportOrgEx(dc, ox + 3, oy + 1, NULL);
    PatBlt(dc, 0, 0, N - 3, N - 1, PATCOPY);
    done("viewport");
    begin();
    SetWindowOrgEx(dc, 2, 5, NULL);
    sel(CreateHatchBrush(HS_FDIAGONAL, RED));
    PatBlt(dc, 2, 5, N, N, PATCOPY);
    done("window");
    begin();
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, 1, 1, NULL);
    SetViewportExtEx(dc, 2, 2, NULL);
    sel(CreateHatchBrush(HS_CROSS, RED));
    PatBlt(dc, 0, 0, N / 2, N / 2, PATCOPY);
    done("scaled");
}

static void shapes(void)
{
    static const char *const names[] = {
        "Rectangle", "Ellipse", "RoundRect", "Polygon", "Pie", "Chord", "FillRgn", "PaintRgn", "FillRect",
        "FillPath", "StrokeAndFillPath", "ExtFloodFill", "PolyPolygon", "FrameRgn", "FrameRect" };
    char n[40];
    for (int m = TRANSPARENT; m <= OPAQUE; m++)
        for (int i = 0; i < 15; i++) {
            static const POINT p[4] = { { 2, 3 }, { 21, 1 }, { 18, 20 }, { 5, 22 } };
            static const INT cnt[1] = { 4 };
            RECT r = { 1, 2, 22, 21 };
            begin();
            HBRUSH b = CreateHatchBrush(HS_DIAGCROSS, RED);
            sel(b);
            SelectObject(dc, GetStockObject(BLACK_PEN));
            SetBkMode(dc, m);
            HRGN g = CreateEllipticRgn(ox + 1, oy + 2, ox + 22, oy + 21), g0 = CreateRectRgn(1, 2, 22, 21);
            switch (i) {
            case 0: Rectangle(dc, 1, 2, 22, 21); break;
            case 1: Ellipse(dc, 1, 2, 22, 21); break;
            case 2: RoundRect(dc, 1, 2, 22, 21, 8, 8); break;
            case 3: Polygon(dc, p, 4); break;
            case 4: Pie(dc, 1, 2, 22, 21, 22, 2, 1, 10); break;
            case 5: Chord(dc, 1, 2, 22, 21, 22, 2, 1, 10); break;
            case 6: FillRgn(dc, g0, b); break;
            case 7: PaintRgn(dc, g0); break;
            case 8: FillRect(dc, &r, b); break;
            case 9: case 10:
                BeginPath(dc);
                Polygon(dc, p, 4);
                EndPath(dc);
                if (i == 9) FillPath(dc); else StrokeAndFillPath(dc);
                break;
            case 11:
                MoveToEx(dc, 0, 12, NULL);
                LineTo(dc, N, 9);
                ExtFloodFill(dc, 5, 5, GetPixel(dc, 5, 5), FLOODFILLSURFACE);
                break;
            case 12: PolyPolygon(dc, p, cnt, 1); break;
            case 13: FrameRgn(dc, g0, b, 5, 4); break;
            case 14: FrameRect(dc, &r, b); break;
            }
            DeleteObject(g);
            DeleteObject(g0);
            wsprintfA(n, "%s-%s", names[i], m == OPAQUE ? "opaque" : "transp");
            done(n);
        }
}

static void operations(void)
{
    static const DWORD rops[] = { PATINVERT, DSTINVERT, BLACKNESS, 0x00A000C9 /* DPa */, 0x00FA0089 /* DPo */,
        0x000F0001 /* Pn */, 0x00A50065 /* PDxn */ };
    static const DWORD rops3[] = { MERGECOPY, PATPAINT, 0x00B8074A /* PSDPxax */, 0x00CA07A9 /* DPSDxax */ };
    char n[40];
    HDC src = CreateCompatibleDC(dc);
    HBITMAP sb = CreateBitmap(N, N, 1, 1, NULL);
    SelectObject(src, sb);
    PatBlt(src, 0, 0, N, N, WHITENESS);
    PatBlt(src, 4, 4, 13, 9, BLACKNESS);
    for (int m = TRANSPARENT; m <= OPAQUE; m++) {
        for (int i = 0; i < 7; i++) {
            begin();
            SetBkMode(dc, m);
            sel(CreateHatchBrush(HS_CROSS, RED));
            PatBlt(dc, 0, 0, N, N, rops[i]);
            wsprintfA(n, "pat%02x-%s", (int)(rops[i] >> 16), m == OPAQUE ? "opaque" : "transp");
            done(n);
        }
        for (int i = 0; i < 4; i++) {
            begin();
            SetBkMode(dc, m);
            sel(CreateHatchBrush(HS_CROSS, RED));
            BitBlt(dc, 0, 0, N, N, src, 0, 0, rops3[i]);
            wsprintfA(n, "blt%02x-%s", (int)(rops3[i] >> 16), m == OPAQUE ? "opaque" : "transp");
            done(n);
        }
        begin();
        SetBkMode(dc, m);
        sel(CreateHatchBrush(HS_CROSS, RED));
        StretchBlt(dc, 0, 0, N, N, src, 2, 2, N / 2, N / 2, MERGECOPY);
        done(m == OPAQUE ? "stretch-opaque" : "stretch-transp");
        for (int r = 1; r <= 16; r++) {
            begin();
            SetBkMode(dc, m);
            sel(CreateHatchBrush(HS_CROSS, RED));
            SetROP2(dc, r);
            Rectangle(dc, 0, 0, N + 1, N + 1);
            wsprintfA(n, "rop2-%d-%s", r, m == OPAQUE ? "opaque" : "transp");
            done(n);
        }
    }
    DeleteDC(src);
    DeleteObject(sb);
}

/* what the origin and the brush read back as */
static void api(void)
{
    static const POINT o[] = { { 3, 5 }, { -1, -2 }, { 11, 9 }, { 1000, -1000 } };
    begin();
    for (int i = 0; i < 4; i++) {
        POINT p = { 77, 77 }, was = { 77, 77 };
        BOOL r = SetBrushOrgEx(dc, o[i].x, o[i].y, &was);
        GetBrushOrgEx(dc, &p);
        wsprintfA(extra + lstrlenA(extra), " %d:%d,%d:%d,%d", r, was.x, was.y, p.x, p.y);
    }
    for (int h = -1; h < 13; h += 1 + 2 * (h == 6)) {
        LOGBRUSH l = { 99, 99, 99 };
        HBRUSH b = CreateHatchBrush(h, RED);
        int n = b ? GetObjectA(b, sizeof l, &l) : 0;
        if (h < 1 || h > 4)
            wsprintfA(extra + lstrlenA(extra), " h%d:%d:%d,%lx,%d", h, n, l.lbStyle, l.lbColor, (int)l.lbHatch);
        DeleteObject(b);
    }
    report("api");
}

static void run(const char *p, int full)
{
    prefix = p;
    patterns();
    origins();
    if (full) {
        api();
        shapes();
        operations();
    }
}

static HBITMAP dib(int bpp, int rgb565)
{
    static struct { BITMAPINFOHEADER h; DWORD c[256]; } bi;
    void *bits;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = N + 8;
    bi.h.biHeight = -(N + 8);
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bpp;
    if (bpp == 1) {
        bi.c[1] = 0xFFFFFF;
    } else if (bpp <= 8) {                      /* the 16 VGA colours, then a colour cube */
        for (int i = 0; i < 16; i++) {
            DWORD v = i & 8 ? 0xFF : 0x80;
            bi.c[i] = i == 7 ? 0xC0C0C0 : i == 8 ? 0x808080 : (i & 1 ? v << 16 : 0) | (i & 2 ? v << 8 : 0) | (i & 4 ? v : 0);
        }
        if (bpp == 8)
            for (int i = 16; i < 232; i++) {
                DWORD k = (DWORD)i - 16;
                bi.c[i] = (k / 36 * 51) << 16 | (k / 6 % 6 * 51) << 8 | (k % 6 * 51);
            }
    } else if (rgb565) {
        bi.h.biCompression = BI_BITFIELDS;
        bi.c[0] = 0xF800; bi.c[1] = 0x7E0; bi.c[2] = 0x1F;
    }
    return CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
}

void __stdcall start(void)
{
    int screen = 0, port = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (*p == '/') {
            if (p[1] == 'A') all = 1;
            if (p[1] == 'C') check = 1;
            if (p[1] == 'S') screen = 1;
            if (p[1] == 'T') port = 1;
        }
    if (!port) {                    /* WIN.INI's run= passes no switches */
        all = screen = 1;
        log_file = CreateFileA("C:\\HATCHPRB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = NULL;
        else
            SetFilePointer(log_file, 0, NULL, FILE_END);
    }
    static const struct { const char *n; int bpp, m565; } f[] = {
        { "32", 32, 0 }, { "24", 24, 0 }, { "565", 16, 1 }, { "555", 16, 0 }, { "8", 8, 0 }, { "4", 4, 0 }, { "1", 1, 0 } };
    dc = CreateCompatibleDC(NULL);
    for (int i = 0; i < 7; i++) {
        HBITMAP b = dib(f[i].bpp, f[i].m565);
        HGDIOBJ old = SelectObject(dc, b);
        run(f[i].n, f[i].bpp == 32 || f[i].bpp == 8);
        SelectObject(dc, old);
        DeleteObject(b);
    }
    if (screen) {
        HDC s = GetDC(NULL);
        wsprintfA(line, "HATCHPRB: screen of %d bits", GetDeviceCaps(s, BITSPIXEL));
        note(line);
        HBITMAP b = CreateCompatibleBitmap(s, N + 8, N + 8);
        HGDIOBJ old = SelectObject(dc, b);
        run("ddb", 0);
        SelectObject(dc, old);
        DeleteObject(b);
        DeleteDC(dc);
        /* a window off the 8-pixel grid, above all others */
        HWND w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE, 205, 99, 50, 50, NULL, NULL,
                                 GetModuleHandleA(NULL), NULL);
        MSG m;
        for (int i = 0; i < 20; i++) {
            while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessageA(&m);
            Sleep(20);
        }
        dc = GetDC(w);
        ox = 3;
        oy = 2;
        run("window", 1);
        ReleaseDC(w, dc);
        dc = s;
        ox = 210;
        oy = 101;
        run("screen", 0);
        ReleaseDC(NULL, s);
        DestroyWindow(w);
    } else {
        DeleteDC(dc);
    }
    if (check) {
        if (same + known != sizeof refs / sizeof refs[0])
            bad++;                      /* cases are missing */
        wsprintfA(line, "HATCHPRB: %d as Windows 98, %d known differences, %d changed", same, known, bad);
        note(line);
        note(bad ? "HATCHPRB: FAIL" : "HATCHPRB: PASS");
    }
    note("HATCHPRB: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(bad != 0);
}
