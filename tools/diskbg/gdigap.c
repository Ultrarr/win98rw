/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08d: how long GDI32 operations hold the others up. Each one runs first
 * alone, then next to a peer process that counts and a high-priority thread
 * that sleeps 10 ms at a time, as in WNDGAP. Run through
 * PROBE=GDIGAP scripts/wndgap.sh. */
#include <windows.h>

struct shared { volatile DWORD ready, stop, active, seen, rounds, gap, last; };
static struct shared *s;
static volatile DWORD quit, ticks, late;

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[200];
        wsprintfA(line, "GDIGAP FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static DWORD since(DWORD now, DWORD last) { return (LONG)(now - last) > 0 ? now - last : 0; }

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = GetTickCount();
        if (!s->active)
            continue;
        DWORD gap = since(now, s->last);
        if (gap > s->gap)
            s->gap = gap;
        s->last = now;
        ++s->rounds;
        s->seen = 1;
    }
}

static DWORD WINAPI ticker(void *arg)
{
    (void)arg;
    while (!quit) {
        DWORD t = GetTickCount();
        Sleep(10);
        DWORD dt = since(GetTickCount(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

/* ---------------------------------------------------------- operations */

#define W 600                       /* what is drawn on: a window and a bitmap like the screen */
#define H 400
#define PW 1280                     /* a photo, 24 bits a pixel */
#define PH 960
#define PTS 1000

static HWND top;
static HDC dc, mem;
static HBITMAP bmp, old;
static BYTE *photo, *copy;
static BITMAPINFOHEADER bi = { sizeof bi, PW, PH, 1, 24, BI_RGB, 0, 0, 0, 0, 0 };
static POINT pts[PTS];
static HRGN comb;

static int blt_screen(void)
{
    int ok = 1;
    for (int i = 0; i < 20; i++)
        ok &= 0 != BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    return ok;
}
static int blt_small(void)
{
    int ok = 1;
    for (int i = 0; i < 3000; i++)
        ok &= 0 != BitBlt(dc, i * 7 % (W - 32), i * 5 % (H - 32), 32, 32, mem, 0, 0, SRCCOPY);
    return ok;
}
static int blt_rop(void) { return BitBlt(mem, 0, 0, W, H, mem, 3, 2, 0x00B8074A); }   /* PSDPxax */
static int blt_stretch(void) { return StretchBlt(dc, 0, 0, W, H, mem, 0, 0, W / 2, H / 2, SRCCOPY); }
static int blt_mask(void)
{
    int ok = 1;
    for (int i = 0; i < 1000; i++) {        /* a sprite: AND, then OR */
        ok &= 0 != BitBlt(mem, i % 500, i % 300, 32, 32, mem, 100, 100, SRCAND);
        ok &= 0 != BitBlt(mem, i % 500, i % 300, 32, 32, mem, 200, 100, SRCPAINT);
    }
    return ok;
}
static int dib_show(void) { return StretchDIBits(dc, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) != 0; }
static int dib_set(void) { return SetDIBitsToDevice(dc, 0, 0, W, H, 0, 0, 0, PH, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS) != 0; }
static int dib_make(void)
{
    HBITMAP b = CreateDIBitmap(dc, &bi, CBM_INIT, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    return b && DeleteObject(b);
}
static int dib_get(void)
{
    BITMAPINFOHEADER o = bi;
    o.biWidth = W;
    o.biHeight = H;
    return GetDIBits(dc, bmp, 0, H, copy, (BITMAPINFO *)&o, DIB_RGB_COLORS) == H;
}
static int dib_section(void)
{
    void *p;
    HBITMAP b = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, NULL, 0);
    return b && DeleteObject(b);
}
static int px_set(void)
{
    for (int i = 0; i < 10000; i++)
        SetPixel(dc, i % W, i / W, RGB(i, i >> 4, 0));
    return 1;
}
static int px_get(void)
{
    COLORREF c = 0;
    for (int i = 0; i < 10000; i++)
        c |= GetPixel(mem, i % W, i / W);
    return c != CLR_INVALID;
}
static int lines(void)
{
    int ok = 1;
    for (int i = 0; i < 2000; i++) {
        MoveToEx(dc, i % W, 0, NULL);
        ok &= 0 != LineTo(dc, W - i % W, H);
    }
    return ok;
}
static int line_poly(void) { return Polyline(dc, pts, PTS); }
static int line_wide(void)
{
    HPEN p = CreatePen(PS_SOLID, 5, RGB(200, 0, 0)), o = SelectObject(dc, p);
    int ok = Polyline(dc, pts, PTS / 4);
    SelectObject(dc, o);
    return DeleteObject(p) && ok;
}
static int line_dash(void)
{
    HPEN p = CreatePen(PS_DASH, 1, RGB(200, 0, 0)), o = SelectObject(dc, p);
    int ok = Polyline(dc, pts, PTS);
    SelectObject(dc, o);
    return DeleteObject(p) && ok;
}
/* one fill of it all: a colour that is dithered, a pattern, the opposite */
static int fill_with(HBRUSH b, DWORD rop)
{
    HGDIOBJ o = SelectObject(mem, b);
    int ok = PatBlt(mem, 0, 0, W, H, rop);
    SelectObject(mem, o);
    return DeleteObject(b) && ok;
}
static int fill_dither(void) { return fill_with(CreateSolidBrush(RGB(70, 130, 180)), PATCOPY); }
static int fill_pattern(void)
{
    static const WORD bits[8] = { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 };
    HBITMAP b = CreateBitmap(8, 8, 1, 1, bits);
    HBRUSH p = CreatePatternBrush(b);
    return DeleteObject(b) && fill_with(p, PATCOPY);
}
static int fill_invert(void) { return PatBlt(mem, 0, 0, W, H, DSTINVERT); }
static int blt_and(void) { return BitBlt(mem, 0, 0, W, H, mem, 3, 2, SRCAND); }
static int polygon(void) { return Polygon(dc, pts, PTS / 4); }
static int rects(void)
{
    int ok = 1;
    for (int i = 0; i < 2000; i++)
        ok &= 0 != Rectangle(dc, i % 500, i % 300, i % 500 + 60, i % 300 + 40);
    return ok;
}
static int ellipses(void)
{
    int ok = 1;
    for (int i = 0; i < 200; i++)
        ok &= 0 != Ellipse(dc, i, i, i + 200, i + 150);
    return ok;
}
static int flood(void)
{
    PatBlt(mem, 0, 0, W, H, WHITENESS);
    return ExtFloodFill(mem, W / 2, H / 2, RGB(255, 255, 255), FLOODFILLSURFACE);
}
static int text(void)
{
    int ok = 1;
    for (int i = 0; i < 1000; i++)
        ok &= 0 != TextOutA(dc, i % 200, i % 380, "The quick brown fox jumps over", 30);
    return ok;
}
static int text_size(void)
{
    int ok = 1;
    SIZE z;
    for (int i = 0; i < 5000; i++)
        ok &= 0 != GetTextExtentPoint32A(dc, "The quick brown fox jumps over", 30, &z);
    return ok;
}
static int text_big(void)
{
    LOGFONTA lf = { .lfHeight = -60 };
    lstrcpyA(lf.lfFaceName, "Arial");
    HFONT f = CreateFontIndirectA(&lf), o = SelectObject(dc, f);
    int ok = TextOutA(dc, 0, 100, "The quick brown fox", 19);
    SelectObject(dc, o);
    return DeleteObject(f) && ok;
}
static int objects(void)
{
    int ok = 1;
    for (int i = 0; i < 3000; i++) {
        HBRUSH b = CreateSolidBrush((COLORREF)i), o = SelectObject(dc, b);
        SelectObject(dc, o);
        ok &= 0 != DeleteObject(b);
    }
    return ok;
}
static int dcs(void)
{
    int ok = 1;
    for (int i = 0; i < 500; i++) {
        HDC d = CreateCompatibleDC(dc);
        HBITMAP b = CreateCompatibleBitmap(dc, 64, 64);
        HGDIOBJ o = SelectObject(d, b);
        SelectObject(d, o);
        ok &= DeleteDC(d) && DeleteObject(b);
    }
    return ok;
}
static int region(void)
{
    /* a comb of 300 teeth, then drawing through it */
    comb = CreateRectRgn(0, 0, 0, 0);
    for (int i = 0; i < 300; i++) {
        HRGN r = CreateRectRgn(i * 2, i % 50, i * 2 + 1, H);
        CombineRgn(comb, comb, r, RGN_OR);
        DeleteObject(r);
    }
    return comb != NULL;
}
static int region_draw(void)
{
    int ok = SelectClipRgn(dc, comb) != ERROR && BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectClipRgn(dc, NULL);
    return DeleteObject(comb) && ok;
}
static int state(void)
{
    int ok = 1;
    for (int i = 0; i < 3000; i++) {
        ok &= SaveDC(dc) != 0;
        SetTextColor(dc, (COLORREF)i);
        SetBkMode(dc, TRANSPARENT);
        ok &= 0 != RestoreDC(dc, -1);
    }
    return ok;
}

/* ---- one long call each: paths, curves, shapes, regions, a picture onto itself */

static HRGN holes;                  /* 300 teeth, as region() makes them */
static HDC m16;                     /* a DIB section of 16 bits a pixel */
static HDC deep[3];                 /* of 16, 24 and 32: the desktop's 8 bits onto them */
static int from8(int i) { return BitBlt(deep[i], 0, 0, W, H, mem, 0, 0, SRCCOPY); }
static int from8_16(void) { return from8(0); }
static int from8_24(void) { return from8(1); }
static int from8_32(void) { return from8(2); }
static int from16_32(void) { return BitBlt(deep[2], 0, 0, W, H, m16, 0, 0, SRCCOPY); }
static int from32_16(void) { return BitBlt(m16, 0, 0, W, H, deep[2], 0, 0, SRCCOPY); }
static int xor16_32(void) { return BitBlt(deep[2], 0, 0, W, H, m16, 0, 0, SRCINVERT); }
static int grow16_32(void) { return StretchBlt(deep[2], 0, 0, W, H, m16, 0, 0, W / 2, H / 2, SRCCOPY); }

static HBRUSH checked(void)         /* a pattern brush */
{
    static const WORD bits[8] = { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 };
    HBITMAP b = CreateBitmap(8, 8, 1, 1, bits);
    HBRUSH p = CreatePatternBrush(b);
    DeleteObject(b);
    return p;
}
/* fn on d with a pen and a brush (NULL: as they are), which go afterwards */
static int with(HDC d, HPEN p, HBRUSH b, int (*fn)(HDC))
{
    HGDIOBJ op = p ? SelectObject(d, p) : NULL, ob = b ? SelectObject(d, b) : NULL;
    int ok = fn(d);
    if (p) { SelectObject(d, op); DeleteObject(p); }
    if (b) { SelectObject(d, ob); DeleteObject(b); }
    return ok;
}
static HPEN pen(int style, int w) { return CreatePen(style, w, RGB(200, 0, 0)); }
static int beziers(HDC d) { return PolyBezier(d, pts, 301); }
static int curved(HDC d) { return BeginPath(d) && PolyBezier(d, pts, 301) && EndPath(d); }
static int do_stroke(HDC d) { return curved(d) && StrokePath(d); }
static int do_fill(HDC d) { return curved(d) && FillPath(d); }
static int do_both(HDC d) { return curved(d) && StrokeAndFillPath(d); }
static int do_ellipse(HDC d) { return Ellipse(d, 0, 0, W, H); }
static int do_round(HDC d) { return RoundRect(d, 0, 0, W, H, 100, 100); }
static int do_rect(HDC d) { return Rectangle(d, 0, 0, W, H); }
static int do_pie(HDC d) { return Pie(d, 0, 0, W, H, W, 0, 0, 0); }
static int do_arc(HDC d) { return Arc(d, 0, 0, W, H, W, 0, 0, 0); }

static int bez_thin(void) { return with(dc, pen(PS_SOLID, 1), NULL, beziers); }
static int bez_dash(void) { return with(dc, pen(PS_DASH, 1), NULL, beziers); }
static int bez_wide(void) { return with(dc, pen(PS_SOLID, 5), NULL, beziers); }
static int path_thin(void) { return with(dc, pen(PS_SOLID, 1), NULL, do_stroke); }
static int path_wide(void) { return with(dc, pen(PS_SOLID, 5), NULL, do_stroke); }
static int path_fill(void) { return with(mem, NULL, CreateSolidBrush(RGB(0, 0, 255)), do_fill); }
static int path_pattern(void) { return with(mem, NULL, checked(), do_fill); }
static int path_both(void) { return with(mem, pen(PS_SOLID, 5), checked(), do_both); }
static int ell_wide(void) { return with(mem, pen(PS_SOLID, 20), checked(), do_ellipse); }
static int ell_pattern(void) { return with(mem, pen(PS_SOLID, 1), checked(), do_ellipse); }
static int ell_xor(void)
{
    SetROP2(mem, R2_XORPEN);
    int ok = ell_pattern();
    SetROP2(mem, R2_COPYPEN);
    return ok;
}
static int round_wide(void) { return with(mem, pen(PS_SOLID, 20), checked(), do_round); }
static int rect_pattern(void) { return with(mem, pen(PS_SOLID, 1), checked(), do_rect); }
static int pie_wide(void) { return with(mem, pen(PS_SOLID, 20), checked(), do_pie); }
static int arc_wide(void) { return with(mem, pen(PS_SOLID, 20), NULL, do_arc); }
static int rect_brush(void)         /* USER32's */
{
    RECT r = { 0, 0, W, H };
    HBRUSH b = checked();
    int ok = FillRect(mem, &r, b);
    return DeleteObject(b) && ok;
}
static int through(HDC d, HDC s, int x, int y, DWORD rop)
{
    int ok = SelectClipRgn(d, holes) != ERROR && BitBlt(d, 0, 0, W, H, s, x, y, rop);
    SelectClipRgn(d, NULL);
    return ok;
}
static int rgn_rop(void) { return through(dc, mem, 0, 0, SRCINVERT); }
static int rgn_self(void) { return through(mem, mem, 3, 2, SRCCOPY); }
static int rgn_self16(void) { return through(m16, m16, 3, 2, SRCCOPY); }
static int rgn_dib(void)
{
    int ok = SelectClipRgn(dc, holes) != ERROR && dib_set();
    SelectClipRgn(dc, NULL);
    return ok;
}
static int rgn_fill(void)
{
    HBRUSH b = checked();
    int ok = FillRgn(mem, holes, b);
    return DeleteObject(b) && ok;
}
static int rgn_invert(void) { return InvertRgn(mem, holes); }
static int rgn_frame(void) { return FrameRgn(mem, holes, GetStockObject(BLACK_BRUSH), 1, 1); }
static int self_grow(void) { return StretchBlt(mem, 0, 0, W, H, mem, 10, 10, W / 2, H / 2, SRCCOPY); }
static int self_shrink(void) { return StretchBlt(mem, 50, 50, W / 2, H / 2, mem, 0, 0, W, H, SRCCOPY); }
static int self_mirror(void) { return StretchBlt(mem, W - 1, 0, -W, H, mem, 0, 0, W, H, SRCCOPY); }
static int self_grow16(void) { return StretchBlt(m16, 0, 0, W, H, m16, 10, 10, W / 2, H / 2, SRCCOPY); }
static int self_mirror16(void) { return StretchBlt(m16, W - 1, 0, -W, H, m16, 0, 0, W, H, SRCCOPY); }
static int self_rop16(void) { return StretchBlt(m16, 0, 0, W, H, m16, 10, 10, W / 2, H / 2, SRCINVERT); }

static const struct op { const char *name; int (*fn)(void); } ops[] = {
    { "blt-screen-20", blt_screen }, { "blt-small-3000", blt_small }, { "blt-rop", blt_rop },
    { "blt-stretch", blt_stretch }, { "blt-mask-2000", blt_mask },
    { "dib-stretch", dib_show }, { "dib-device", dib_set }, { "dib-bitmap", dib_make }, { "dib-get", dib_get },
    { "dib-section", dib_section },
    { "pixel-set-10000", px_set }, { "pixel-get-10000", px_get },
    { "line-2000", lines }, { "polyline-1000", line_poly }, { "polyline-wide", line_wide }, { "polygon-250", polygon },
    { "rect-2000", rects }, { "ellipse-200", ellipses }, { "flood", flood },
    { "text-1000", text }, { "text-extent-5000", text_size }, { "text-big", text_big },
    { "object-3000", objects }, { "dc-500", dcs }, { "region-300", region }, { "region-draw", region_draw },
    { "state-3000", state },
    { "polyline-dash", line_dash }, { "fill-dither", fill_dither }, { "fill-pattern", fill_pattern },
    { "fill-invert", fill_invert }, { "blt-and", blt_and },
    { "bezier-100", bez_thin }, { "bezier-dash", bez_dash }, { "bezier-wide", bez_wide },
    { "path-stroke", path_thin }, { "path-wide", path_wide }, { "path-fill", path_fill },
    { "path-pattern", path_pattern }, { "path-both", path_both }, { "ellipse-wide", ell_wide },
    { "ellipse-pattern", ell_pattern }, { "ellipse-xor", ell_xor }, { "round-wide", round_wide },
    { "rect-pattern", rect_pattern }, { "pie-wide", pie_wide }, { "arc-wide", arc_wide },
    { "fillrect-pattern", rect_brush }, { "region-xor", rgn_rop }, { "region-self", rgn_self },
    { "region-self16", rgn_self16 }, { "region-dib", rgn_dib }, { "region-fill", rgn_fill },
    { "region-invert", rgn_invert }, { "region-frame", rgn_frame }, { "self-grow", self_grow },
    { "self-shrink", self_shrink }, { "self-mirror", self_mirror }, { "self-grow16", self_grow16 },
    { "self-mirror16", self_mirror16 }, { "self-xor16", self_rop16 },
    { "from8-16", from8_16 }, { "from8-24", from8_24 }, { "from8-32", from8_32 },
    { "from16-32", from16_32 }, { "from32-16", from32_16 }, { "xor16-32", xor16_32 }, { "grow16-32", grow16_32 },
};
#define NOPS (sizeof ops / sizeof ops[0])
static DWORD alone[NOPS];

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

/* the surfaces of from8 and what follows it: 2 MB that the operations before it do without */
static void make_deep(void)
{
    BITMAPINFOHEADER o = bi;
    void *bits;
    o.biWidth = W;
    o.biHeight = H;
    for (int i = 0; i < 3; i++) {
        o.biBitCount = (WORD)(16 + 8 * i);
        deep[i] = CreateCompatibleDC(dc);
        check(deep[i] && SelectObject(deep[i], CreateDIBSection(dc, (BITMAPINFO *)&o, DIB_RGB_COLORS, &bits, NULL, 0)) && from8(i), "16 to 32 bits");
    }
}

static void run(int with_peer)
{
    for (DWORD i = 0; i < NOPS; i++) {
        if (ops[i].fn == from8_16 && !deep[0])
            make_deep();
        pump();
        Sleep(30);
        if (with_peer) {
            s->seen = 0;
            s->last = GetTickCount();
            s->active = 1;
            while (!s->seen)
                Sleep(1);
            s->rounds = s->gap = 0;
            ticks = late = 0;
        }
        DWORD t = s->last = GetTickCount();
        int ok = ops[i].fn();
        DWORD now = GetTickCount();
        s->active = 0;
        check(ok, ops[i].name);
        if (!with_peer) {
            alone[i] = since(now, t);
            continue;
        }
        DWORD tail = since(now, s->last), gap = s->gap, count = s->rounds;
        Sleep(20);
        char line[200];
        wsprintfA(line, "GDIGAP %s alone_ms=%lu ms=%lu gap_ms=%lu late_ms=%lu peer=%lu\r\n", ops[i].name, alone[i],
                  since(now, t), tail > gap ? tail : gap, late, count);
        emit(line);
    }
}

void WINAPI start(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "GdiGap");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    if (lstrcmpiA(GetCommandLineA(), "GDIGAP.EXE peer") == 0) {
        peer();
        ExitProcess(0);
    }
    HDC sdc = GetDC(NULL);
    char line[80];
    wsprintfA(line, "GDIGAP start bpp=%d\r\n", GetDeviceCaps(sdc, BITSPIXEL));
    ReleaseDC(NULL, sdc);
    emit(line);
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    check(period != NULL, "WINMM");
    ((UINT (WINAPI *)(UINT))period)(1);
    photo = VirtualAlloc(NULL, PW * 3 * PH, MEM_COMMIT, PAGE_READWRITE);
    copy = VirtualAlloc(NULL, W * 4 * H, MEM_COMMIT, PAGE_READWRITE);
    check(photo && copy, "memory");
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW * 3; x++)
            photo[y * PW * 3 + x] = (BYTE)(x + y);
    for (int i = 0; i < PTS; i++) {
        pts[i].x = i * 377 % W;
        pts[i].y = i * 211 % H;
    }
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL),
                     .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1), .hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                     .lpszClassName = "GdiGap" };
    check(RegisterClassA(&wc) != 0, "class");
    top = CreateWindowExA(WS_EX_TOPMOST, "GdiGap", "Text", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    check(top != NULL, "window");
    dc = GetDC(top);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, W, H);
    check(dc && mem && bmp, "bitmap");
    old = SelectObject(mem, bmp);
    for (DWORD t = GetTickCount(); GetTickCount() - t < 2000; Sleep(10))
        pump();                     /* the desktop has settled */
    check(PatBlt(mem, 0, 0, W, H, WHITENESS) && dib_set() && BitBlt(mem, 0, 0, W, H, dc, 0, 0, SRCCOPY), "picture");
    check(region(), "region");
    holes = comb;
    BITMAPINFOHEADER o = bi;
    o.biWidth = W;
    o.biHeight = H;
    o.biBitCount = 16;
    void *bits;
    m16 = CreateCompatibleDC(dc);
    check(m16 && SelectObject(m16, CreateDIBSection(dc, (BITMAPINFO *)&o, DIB_RGB_COLORS, &bits, NULL, 0)), "16 bits");
    check(BitBlt(m16, 0, 0, W, H, mem, 0, 0, SRCCOPY), "picture 16");
    run(0);
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "GDIGAP.EXE peer";
    check(CreateProcessA("C:\\GDIGAP.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "peer");
    while (!s->ready)
        Sleep(1);
    DWORD id;                           /* Windows 98 wants a place for it */
    HANDLE tick = CreateThread(NULL, 0, ticker, NULL, 0, &id);
    check(tick && SetThreadPriority(tick, THREAD_PRIORITY_TIME_CRITICAL), "ticker");
    run(1);
    s->stop = quit = 1;
    WaitForSingleObject(pi.hProcess, 5000);
    emit("GDIGAP done\r\n");
    ExitProcess(0);
}
