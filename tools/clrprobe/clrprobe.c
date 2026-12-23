/* CLRPROBE.EXE - which pixel a colour becomes in each drawing call, on
 * Windows 98 and win98rw. Every call draws 1536 colours (ramps of grey,
 * red, green and blue with all 256 levels, and 512 mixed ones), each in a
 * cell of 4x4 pixels, and the four pixels at the top left of each cell are read
 * back as they are stored. A line per call goes to the log:
 *   CLR <surface>-<call> <crc32> <the first of the other calls with the same pixels, or ->
 * The surfaces are bitmaps in memory of 16 and 24 bits (565, 555, 24); with
 * /S also the screen and a bitmap compatible with it (ddb8, ddb16), and the
 * pixels go to C:\CLRnn.BIN (nn: the screen's bits) and C:\CLRMEM.BIN, which
 * tools/clrprobe/clrcmp.py compares. /8, /16: the screen gets that depth
 * first. The log goes to port E9h, the emulator's debug console, and with /S
 * to C:\CLRPROBE.LOG as well (appended).
 * /C draws on ddb8 and in memory and checks every line against clrref.h, what
 * Windows 98 SE logged, ending in "CLRPROBE: PASS" or "CLRPROBE: FAIL"
 * (docs/cleanroom/colours.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#include "clrref.h"

#define CELLS 1536
#define ACROSS 64
#define W (ACROSS * 4)
#define H (CELLS / ACROSS * 4)
#define CUBE 33                     /* levels 0, 8 .. 248, 255 a channel */

static HANDLE log_file, bin;
static int check, same, bad, screen_bits;
static char line[300];
static const char *surface;
static HDC dc;
static int ox, oy;                  /* where the picture is in dc */
static int bpp;                     /* of the pixels read */
static const BYTE *mem;             /* a DIB section's bits, else NULL */
static HBITMAP grab;                /* a device bitmap the picture is copied to */
static COLORREF col[CELLS];
static DWORD got[CELLS * 4];
static BYTE raw[W * (CUBE * CUBE * CUBE / W + 1) * 4];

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

static DWORD crc_of(const void *p, DWORD n)
{
    static DWORD t[256];
    if (!t[1])
        for (DWORD i = 0; i < 256; i++) {
            DWORD c = i;
            for (int k = 0; k < 8; k++)
                c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
            t[i] = c;
        }
    DWORD c = 0xFFFFFFFF;
    for (const BYTE *b = p; n--; b++)
        c = c >> 8 ^ t[(c ^ *b) & 255];
    return ~c;
}

static void colours(void)
{
    DWORD s = 1;
    for (int i = 0; i < CELLS; i++) {
        int v = i & 255;
        s = s * 1664525 + 1013904223;
        switch (i >> 8) {
        case 0: col[i] = RGB(v, v, v); break;
        case 1: col[i] = RGB(v, 0, 0); break;
        case 2: col[i] = RGB(0, v, 0); break;
        case 3: col[i] = RGB(0, 0, v); break;
        default: col[i] = s >> 8 & 0xFFFFFF;
        }
    }
}

static DWORD bgr(COLORREF c) { return (DWORD)GetRValue(c) << 16 | (DWORD)GetGValue(c) << 8 | GetBValue(c); }

/* w x h pixels of the picture as they are stored, into raw, w * bpp / 8
 * (even) bytes a row */
static void fetch(int w, int h)
{
    int pitch = (w * bpp / 8 + 1) & ~1;
    GdiFlush();
    if (mem) {
        int from = (W * bpp / 8 + 3) & ~3;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < pitch; x++)
                raw[y * pitch + x] = mem[y * from + x];
        return;
    }
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(m, grab);
    BitBlt(m, 0, 0, w, h, dc, ox, oy, SRCCOPY);
    SelectObject(m, old);
    DeleteDC(m);
    GetBitmapBits(grab, pitch * h, raw);
}

static DWORD raw_at(int x, int y)
{
    const BYTE *p = raw + y * ((W * bpp / 8 + 1) & ~1) + x * bpp / 8;
    DWORD v = 0;
    for (int i = 0; i < bpp / 8 && i < 3; i++)
        v |= (DWORD)p[i] << 8 * i;
    return v;
}

static struct { DWORD crc; char name[40]; } seen[64];
static int nseen;

static void put(const char *name, const void *p, DWORD bytes, int width)
{
    DWORD c = crc_of(p, bytes);
    int i = 0;
    while (i < nseen && seen[i].crc != c)
        i++;
    wsprintfA(line, "CLR %s-%s %08lx %s", surface, name, c, i < nseen ? seen[i].name : "-");
    if (i == nseen && nseen < 64) {
        seen[nseen].crc = c;
        lstrcpyA(seen[nseen++].name, name);
    }
    note(line);
    if (bin) {                      /* a head of 64 bytes: "CLR1", bytes, bytes a value, the name */
        static struct { char id[4]; DWORD bytes, width; char name[52]; } h;
        DWORD n;
        memset(&h, 0, sizeof h);
        h.id[0] = 'C'; h.id[1] = 'L'; h.id[2] = 'R'; h.id[3] = '1';
        h.bytes = bytes;
        h.width = (DWORD)width;
        wsprintfA(h.name, "%s-%s", surface, name);
        WriteFile(bin, &h, sizeof h, &n, NULL);
        WriteFile(bin, p, bytes, &n, NULL);
    }
    if (check) {
        for (unsigned k = 0; k < sizeof refs / sizeof refs[0]; k++) {
            if (!lstrcmpA(refs[k], line)) {
                same++;
                return;
            }
        }
        bad++;
        note("CLRPROBE: the line above differs from Windows 98");
    }
}

static void clear(DWORD rop) { PatBlt(dc, ox, oy, W, H, rop); }

/* the picture's cells */
static void report(const char *name)
{
    static BYTE out[CELLS * 4 * 3];
    fetch(W, H);
    int b = bpp / 8 < 3 ? bpp / 8 : 3, n = 0;
    for (int i = 0; i < CELLS; i++)
        for (int k = 0; k < 4; k++) {
            DWORD v = raw_at(i % ACROSS * 4 + (k & 1), i / ACROSS * 4 + (k >> 1));
            for (int j = 0; j < b; j++)
                out[n++] = (BYTE)(v >> 8 * j);
        }
    put(name, out, (DWORD)n, b);
}

enum { SETPIXEL, SETPIXELV, NEAREST, PEN_ROW, PEN_COLUMN, PEN_SLOPE, PEN_NOT, PEN_XOR, PEN_WIDE, PEN_DOT, PEN_GAP, PEN_GEO, PEN_RECT,
       PEN_ELLIPSE, PEN_ROUND, PEN_POLY, PEN_POLYGON, PEN_PATH, TEXT, TEXT_CELL, TEXT_OPAQUE, BRUSH_FILLRECT, BRUSH_PATBLT, BRUSH_RECT, BRUSH_ELLIPSE,
       BRUSH_FRAME, BRUSH_RGN, BRUSH_PATH, FLOOD, MONO_TEXT, MONO_BK, MONO_BRUSH, MONO_BRUSH_BK, HATCH, HATCH_BK, FLOOD_KEY, FLOOD_BORDER, CALLS };
static const char *const names[CALLS] = {
    "SetPixel", "SetPixelV", "GetNearestColor", "pen-row", "pen-column", "pen-slope", "pen-notcopy", "pen-xor", "pen-wide", "pen-dot", "pen-gap",
    "pen-geometric", "pen-Rectangle", "pen-Ellipse", "pen-RoundRect", "pen-Polyline", "pen-Polygon", "pen-StrokePath", "text", "text-cell",
    "text-opaque", "brush-FillRect", "brush-PatBlt", "brush-Rectangle", "brush-Ellipse", "brush-FrameRect", "brush-FillRgn", "brush-FillPath",
    "brush-FloodFill", "mono-text", "mono-bk", "monobrush-text", "monobrush-bk", "hatch", "hatch-bk", "floodkey-surface", "floodkey-border" };

static void one(int call, int i, HDC ones, HDC zeros)
{
    COLORREF c = col[i];
    int x = ox + i % ACROSS * 4, y = oy + i / ACROSS * 4;
    RECT r = { x, y, x + 4, y + 4 };
    HGDIOBJ o = NULL, was = NULL;
    if (call >= PEN_ROW && call <= PEN_PATH) {
        LOGBRUSH l = { BS_SOLID, c, 0 };
        o = call == PEN_GEO ? ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_SQUARE, 3, &l, 0, NULL)
          : CreatePen(call == PEN_DOT ? PS_DOT : call == PEN_GAP ? PS_DASH : PS_SOLID, call == PEN_WIDE ? 3 : 1, call == PEN_GAP ? 0 : c);
        was = SelectObject(dc, o);
    } else if ((call >= BRUSH_FILLRECT && call <= FLOOD) || call == HATCH || call == HATCH_BK) {
        o = call >= HATCH ? CreateHatchBrush(HS_DIAGCROSS, call == HATCH ? c : 0) : CreateSolidBrush(c);
        if (call == BRUSH_PATBLT || call == BRUSH_RECT || call == BRUSH_ELLIPSE || call == BRUSH_PATH || call >= FLOOD)
            was = SelectObject(dc, o);
    }
    switch (call) {
    case SETPIXEL: got[i] = SetPixel(dc, x, y, c); break;
    case SETPIXELV: SetPixelV(dc, x, y, c); break;
    case NEAREST: got[i] = GetNearestColor(dc, c); break;
    case PEN_NOT: SetROP2(dc, R2_NOTCOPYPEN); goto row;
    case PEN_XOR: SetROP2(dc, R2_XORPEN); goto row;
    case PEN_WIDE: case PEN_GEO: MoveToEx(dc, x + 1, y + 1, NULL); LineTo(dc, x + 2, y + 1); break;
    case PEN_DOT: case PEN_ROW: row: MoveToEx(dc, x, y, NULL); LineTo(dc, x + 4, y); break;
    case PEN_GAP:                   /* a dash is 18 pixels, the gap after it 6 */
        SetBkColor(dc, c);
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        MoveToEx(dc, x - 19, y, NULL);
        LineTo(dc, x + 4, y);
        RestoreDC(dc, -1);
        break;
    case PEN_COLUMN: MoveToEx(dc, x, y, NULL); LineTo(dc, x, y + 4); break;
    case PEN_SLOPE: MoveToEx(dc, x, y, NULL); LineTo(dc, x + 4, y + 4); break;
    case BRUSH_RECT: case PEN_RECT: Rectangle(dc, x, y, x + 4, y + 4); break;
    case BRUSH_ELLIPSE: Ellipse(dc, x - 1, y - 1, x + 4, y + 4); break;
    case PEN_ELLIPSE: Ellipse(dc, x, y, x + 3, y + 3); break;
    case PEN_ROUND: RoundRect(dc, x, y, x + 4, y + 4, 2, 2); break;
    case PEN_POLY: case PEN_POLYGON: {
        POINT p[4] = { { x, y }, { x + 3, y }, { x + 3, y + 3 }, { x, y + 3 } };
        if (call == PEN_POLY) Polyline(dc, p, 4); else Polygon(dc, p, 4);
        break;
    }
    case PEN_PATH: BeginPath(dc); MoveToEx(dc, x, y, NULL); LineTo(dc, x + 3, y); EndPath(dc); StrokePath(dc); break;
    case TEXT: SetTextColor(dc, c); ExtTextOutA(dc, x - 2, y - 4, ETO_CLIPPED, &r, "\xDB", 1, NULL); break;
    case TEXT_CELL: SetBkColor(dc, c); ExtTextOutA(dc, x - 2, y - 4, ETO_CLIPPED, &r, " ", 1, NULL); break;
    case TEXT_OPAQUE: SetBkColor(dc, c); ExtTextOutA(dc, x, y, ETO_OPAQUE, &r, "", 0, NULL); break;
    case BRUSH_FILLRECT: FillRect(dc, &r, o); break;
    case BRUSH_PATBLT: PatBlt(dc, x, y, 4, 4, PATCOPY); break;
    case BRUSH_FRAME: FrameRect(dc, &r, o); break;
    case BRUSH_RGN: {
        HRGN g = CreateRectRgn(x, y, x + 4, y + 4);
        FillRgn(dc, g, o);
        DeleteObject(g);
        break;
    }
    case BRUSH_PATH: BeginPath(dc); Rectangle(dc, x, y, x + 4, y + 4); EndPath(dc); FillPath(dc); break;
    case FLOOD:
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        ExtFloodFill(dc, x, y, 0, FLOODFILLSURFACE);
        RestoreDC(dc, -1);
        break;
    case MONO_TEXT: SetTextColor(dc, c); BitBlt(dc, x, y, 4, 4, zeros, 0, 0, SRCCOPY); break;
    case MONO_BK: SetBkColor(dc, c); BitBlt(dc, x, y, 4, 4, ones, 0, 0, SRCCOPY); break;
    case MONO_BRUSH: SetTextColor(dc, c); PatBlt(dc, x, y, 4, 4, PATCOPY); break;
    case MONO_BRUSH_BK: SetBkColor(dc, c); PatBlt(dc, x, y, 4, 4, PATCOPY); break;
    case HATCH: case HATCH_BK: SetBkColor(dc, call == HATCH ? 0 : c); PatBlt(dc, x, y, 4, 4, PATCOPY); break;
    case FLOOD_KEY: {               /* is a pixel of SetPixel's the colour? */
        SetPixelV(dc, x, y, c);
        SetPixelV(dc, x + 1, y, c);
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        got[i] = (DWORD)ExtFloodFill(dc, x, y, c, FLOODFILLSURFACE);
        RestoreDC(dc, -1);
        break;
    }
    case FLOOD_BORDER:
        SetPixelV(dc, x + 1, y, c);
        SetPixelV(dc, x, y + 1, c);
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        got[i] = (DWORD)ExtFloodFill(dc, x, y, c, FLOODFILLBORDER);
        RestoreDC(dc, -1);
        break;
    }
    if (was)
        SelectObject(dc, was);
    if (o)
        DeleteObject(o);
}

static void calls(void)
{
    WORD none[8] = { 0 }, all[8] = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
    HBITMAP b0 = CreateBitmap(8, 8, 1, 1, none), b1 = CreateBitmap(8, 8, 1, 1, all);
    HDC zeros = CreateCompatibleDC(NULL), ones = CreateCompatibleDC(NULL);
    HGDIOBJ o0 = SelectObject(zeros, b0), o1 = SelectObject(ones, b1);
    HBRUSH p0 = CreatePatternBrush(b0), p1 = CreatePatternBrush(b1);
    for (int k = 0; k < CALLS; k++) {
        clear(k == FLOOD || k == HATCH_BK || k == PEN_XOR || k == PEN_ROW ? BLACKNESS : WHITENESS);
        SelectObject(dc, GetStockObject(k == FLOOD_KEY || k == FLOOD_BORDER ? GRAY_BRUSH : k == MONO_BRUSH || k == MONO_BRUSH_BK ? WHITE_BRUSH : NULL_BRUSH));
        if (k == MONO_BRUSH || k == MONO_BRUSH_BK)
            SelectObject(dc, k == MONO_BRUSH ? p0 : p1);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, GetStockObject(OEM_FIXED_FONT));
        SetBkMode(dc, OPAQUE);
        SetTextColor(dc, 0);
        SetBkColor(dc, 0xFFFFFF);
        SetROP2(dc, R2_COPYPEN);
        for (int i = 0; i < CELLS; i++)
            one(k, i, ones, zeros);
        if (k == SETPIXEL || k == NEAREST || k >= FLOOD_KEY)
            put(k == SETPIXEL ? "SetPixel-answer" : names[k], got, CELLS * 4, 4);
        if (k != NEAREST)
            report(k == FLOOD_KEY ? "floodkey-surface-pixels" : k == FLOOD_BORDER ? "floodkey-border-pixels" : names[k]);
    }
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    SelectObject(zeros, o0);
    SelectObject(ones, o1);
    DeleteDC(zeros);
    DeleteDC(ones);
    DeleteObject(p0);
    DeleteObject(p1);
    DeleteObject(b0);
    DeleteObject(b1);
}

/* ------------------------------------------------------------- bitmaps */

static struct { BITMAPINFOHEADER h; DWORD c[256]; } bi;
static BYTE src[(W * 4) * (CUBE * CUBE * CUBE / W + 1)];

static COLORREF cube_at(int i)
{
    int r = i / (CUBE * CUBE) * 8, g = i / CUBE % CUBE * 8, b = i % CUBE * 8;
    return RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

static void head(int bits, int w, int h, int rgb565)
{
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = -h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bits;
    if (rgb565) {
        bi.h.biCompression = BI_BITFIELDS;
        bi.c[0] = 0xF800;
        bi.c[1] = 0x7E0;
        bi.c[2] = 0x1F;
    }
}

/* n colours as a bitmap W across, of 24 or 32 bits */
static int fill_src(int bits, int n, COLORREF (*at)(int))
{
    int h = (n + W - 1) / W, pitch = W * bits / 8;
    memset(src, 0, sizeof src);
    for (int i = 0; i < n; i++) {
        DWORD v = bgr(at(i));
        BYTE *p = src + i / W * pitch + i % W * (bits / 8);
        p[0] = (BYTE)v;
        p[1] = (BYTE)(v >> 8);
        p[2] = (BYTE)(v >> 16);
    }
    head(bits, W, h, 0);
    return h;
}

static COLORREF col_at(int i) { return col[i]; }

static void rows(const char *name, int h)
{
    fetch(W, h);
    int b = bpp / 8 < 3 ? bpp / 8 : 3;
    if (bpp == 32)
        for (int i = 0; i < W * h; i++)
            for (int k = 0; k < 3; k++)
                raw[i * 3 + k] = raw[i * 4 + k];
    put(name, raw, (DWORD)(W * h * b), b);
}

/* all of a brush's 8x8 tile, 384 colours at a time */
static void tiles(void)
{
    char n[20];
    for (int t = 0; t < CELLS / 384; t++) {
        clear(BLACKNESS);
        for (int i = 0; i < 384; i++) {
            HBRUSH b = CreateSolidBrush(col[t * 384 + i]);
            RECT r = { ox + i % 32 * 8, oy + i / 32 * 8, ox + i % 32 * 8 + 8, oy + i / 32 * 8 + 8 };
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        wsprintfA(n, "tiles-%d", t);
        rows(n, H);
    }
}

/* h rows of src through each call that takes them */
static void ways(const char *what, int h)
{
    char n[40];
    void *p;
    clear(BLACKNESS);
    SetDIBitsToDevice(dc, ox, oy, W, h, 0, 0, 0, h, src, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    wsprintfA(n, "%s-SetDIBitsToDevice", what);
    rows(n, h);
    clear(BLACKNESS);
    StretchDIBits(dc, ox, oy, W, h, 0, 0, W, h, src, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    wsprintfA(n, "%s-StretchDIBits", what);
    rows(n, h);
    HDC m = CreateCompatibleDC(dc);
    HBITMAP b = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, NULL, 0);
    if (b) {
        int bytes = ((W * bi.h.biBitCount + 31) / 32 * 4) * h;
        for (int i = 0; i < bytes; i++)
            ((BYTE *)p)[i] = src[i];
        HGDIOBJ old = SelectObject(m, b);
        clear(BLACKNESS);
        BitBlt(dc, ox, oy, W, h, m, 0, 0, SRCCOPY);
        wsprintfA(n, "%s-BitBlt", what);
        rows(n, h);
        SetStretchBltMode(dc, COLORONCOLOR);
        clear(BLACKNESS);
        StretchBlt(dc, ox, oy, W * 2, h, m, 0, 0, W, h, SRCCOPY);
        wsprintfA(n, "%s-StretchBlt", what);
        rows(n, h);
        SelectObject(m, old);
        DeleteObject(b);
    }
    if (!mem) {                     /* into the screen's own format */
        b = CreateDIBitmap(dc, &bi.h, CBM_INIT, src, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        HGDIOBJ old = SelectObject(m, b);
        clear(BLACKNESS);
        BitBlt(dc, ox, oy, W, h, m, 0, 0, SRCCOPY);
        wsprintfA(n, "%s-CreateDIBitmap", what);
        rows(n, h);
        SelectObject(m, old);
        SetDIBits(dc, b, 0, h, src, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        old = SelectObject(m, b);
        clear(BLACKNESS);
        BitBlt(dc, ox, oy, W, h, m, 0, 0, SRCCOPY);
        wsprintfA(n, "%s-SetDIBits", what);
        rows(n, h);
        SelectObject(m, old);
        DeleteObject(b);
    }
    DeleteDC(m);
}

static void bitmaps(void)
{
    ways("rgb24", fill_src(24, CELLS, col_at));
    ways("rgb32", fill_src(32, CELLS, col_at));
    for (int f = 0; f < 2; f++) {               /* every pixel value of 11 bits, spread */
        head(16, W, 8, f);
        for (int i = 0; i < W * 8; i++)
            ((WORD *)src)[i] = (WORD)(i * 32 + i / 32 + (i & 31));
        ways(f ? "rgb565" : "rgb555", 8);
    }
    for (int t = 0; t < 6; t++) {               /* a colour table a call */
        char n[20];
        head(8, W, 1, 0);
        for (int i = 0; i < 256; i++) {
            bi.c[i] = bgr(col[t * 256 + i]);
            src[i] = (BYTE)i;
        }
        wsprintfA(n, "table8-%d", t);
        ways(n, 1);
    }
    for (int t = 0; t < 4; t++) {
        char n[20];
        head(4, W, 1, 0);
        for (int i = 0; i < 16; i++)
            bi.c[i] = bgr(col[t * 16 * 5 + 1024 + i]);
        for (int i = 0; i < W / 2; i++)
            src[i] = (BYTE)(((i * 2) & 15) << 4 | ((i * 2 + 1) & 15));
        wsprintfA(n, "table4-%d", t);
        ways(n, 1);
        head(1, W, 1, 0);
        bi.c[0] = bgr(col[t * 100 + 1024]);
        bi.c[1] = bgr(col[t * 100 + 1025]);
        for (int i = 0; i < W / 8; i++)
            src[i] = 0x55;
        wsprintfA(n, "table1-%d", t);
        ways(n, 1);
    }
    /* a bitmap of 1 bit a pixel in a memory DC: do its colours come from
     * its table or from the DC it goes to? */
    for (int t = 0; t < 3; t++) {
        static const DWORD tab[3][2] = { { 0, 0xFFFFFF }, { 0xFFFFFF, 0 }, { 0x602010, 0xE0A060 } };
        char n[20];
        head(1, W, 1, 0);
        bi.c[0] = tab[t][0];
        bi.c[1] = tab[t][1];
        for (int i = 0; i < W / 8; i++)
            src[i] = 0x35;
        SetTextColor(dc, RGB(200, 20, 100));
        SetBkColor(dc, RGB(20, 220, 180));
        wsprintfA(n, "mono-%d", t);
        ways(n, 1);
        SetTextColor(dc, 0);
        SetBkColor(dc, 0xFFFFFF);
    }
    if (!mem)
        ways("cube", fill_src(24, CUBE * CUBE * CUBE, cube_at));
}

/* a palette of 64 colours of its own, realized */
static void own_palette(void)
{
    static struct { WORD v, n; PALETTEENTRY e[64]; } lp = { 0x300, 64, { { 0, 0, 0, 0 } } };
    for (int i = 0; i < 64; i++)
        *(DWORD *)&lp.e[i] = col[1100 + i * 3];
    HPALETTE p = CreatePalette((LOGPALETTE *)&lp), old = SelectPalette(dc, p, FALSE);
    RealizePalette(dc);
    ways("palette-cube", fill_src(24, CUBE * CUBE * CUBE, cube_at));
    ways("palette-rgb24", fill_src(24, CELLS, col_at));
    for (int t = 0; t < 6; t++) {
        char n[20];
        head(8, W, 1, 0);
        for (int i = 0; i < 256; i++) {
            bi.c[i] = bgr(col[t * 256 + i]);
            src[i] = (BYTE)i;
        }
        wsprintfA(n, "palette-table8-%d", t);
        ways(n, 1);
    }
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    DeleteObject(p);
}

static void run(const char *name)
{
    surface = name;
    nseen = 0;
    calls();
    tiles();
    bitmaps();
    if (!mem && bpp == 8)
        own_palette();
}

static void depth(int bits)
{
    DEVMODEA m;
    memset(&m, 0, sizeof m);
    m.dmSize = sizeof m;
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    m.dmPelsWidth = 640;
    m.dmPelsHeight = 480;
    m.dmBitsPerPel = (DWORD)bits;
    wsprintfA(line, "CLRPROBE: ChangeDisplaySettings %d: %ld", bits, ChangeDisplaySettingsA(&m, 0));
    note(line);
    if (!check)
        Sleep(2000);                    /* the window of the driver that Windows 98 loads */
}

static void on_screen(void)
{
    HWND w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE, 20, 20, W * 2 + 8, 200, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);
    MSG m;
    SetCursorPos(639, 479);
    for (int i = 0; i < 20; i++) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(20);
    }
    HDC s = GetDC(w);
    screen_bits = bpp = GetDeviceCaps(s, BITSPIXEL);
    wsprintfA(line, "CLRPROBE: screen of %d bits", bpp);
    note(line);
    if (!check) {
        wsprintfA(line, "C:\\CLR%d.BIN", bpp);
        bin = CreateFileA(line, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (bin == INVALID_HANDLE_VALUE)
            bin = NULL;
    }
    grab = CreateCompatibleBitmap(s, W, 160);
    mem = NULL;
    dc = s;
    ox = 4;
    oy = 4;
    if (!check)
        run("screen");
    HBITMAP b = CreateCompatibleBitmap(s, W * 2, 160);
    dc = CreateCompatibleDC(s);
    ox = oy = 0;
    HGDIOBJ old = SelectObject(dc, b);
    run(bpp == 8 ? "ddb8" : "ddb16");
    SelectObject(dc, old);
    DeleteObject(b);
    DeleteDC(dc);
    DeleteObject(grab);
    if (bin)
        CloseHandle(bin);
    bin = NULL;
    ReleaseDC(w, s);
    DestroyWindow(w);
}

void __stdcall start(void)
{
    int screen = 0, d8 = 0, d16 = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (*p == '/') {
            if (p[1] == 'C') check = 1;
            if (p[1] == 'S') screen = 1;
            if (p[1] == '8') d8 = 1;
            if (p[1] == '1') d16 = 1;
        }
    colours();
    if (check) {
        depth(8);
        on_screen();
        ChangeDisplaySettingsA(NULL, 0);
    } else if (screen) {
        log_file = CreateFileA("C:\\CLRPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = NULL;
        else
            SetFilePointer(log_file, 0, NULL, FILE_END);
        if (!d8 && !d16)
            on_screen();
        if (d8) {
            depth(8);
            on_screen();
        }
        if (d16) {
            depth(16);
            on_screen();
        }
    }
    static const struct { const char *n; int bits, m565; } f[] = { { "565", 16, 1 }, { "555", 16, 0 }, { "24", 24, 0 } };
    dc = CreateCompatibleDC(NULL);
    ox = oy = 0;
    if (screen && !check)
        bin = CreateFileA("C:\\CLRMEM.BIN", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (bin == INVALID_HANDLE_VALUE)
        bin = NULL;
    for (int i = 0; i < 3; i++) {
        void *p;
        head(f[i].bits, W, H + 8, f[i].m565);
        HBITMAP b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, NULL, 0);
        HGDIOBJ old = SelectObject(dc, b);
        mem = p;
        bpp = f[i].bits;
        run(f[i].n);
        SelectObject(dc, old);
        DeleteObject(b);
    }
    DeleteDC(dc);
    if (bin)
        CloseHandle(bin);
    if (check) {
        if (same != sizeof refs / sizeof refs[0])
            bad++;                      /* cases are missing */
        wsprintfA(line, "CLRPROBE: %d as Windows 98, %d otherwise", same, bad);
        note(line);
        note(bad ? "CLRPROBE: FAIL" : "CLRPROBE: PASS");
    }
    note("CLRPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(bad != 0);
}
