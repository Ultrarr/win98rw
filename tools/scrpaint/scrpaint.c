/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drawing on the screen itself, through the installed display driver, on
 * Windows 98 and win98rw (docs/testing/gd5429.md, H08d). GUITEST's checks
 * of drawing (tests/guitest/paints.c) look at bitmaps in memory; here
 * the pixels are read back from the frame buffer.
 *
 *   1. 18 pictures alone, a sum for each.
 *      ScrollDC: what it moves and what it leaves to be painted.
 *   2. The same next to a second process that draws and checks its own
 *      window in other rows, so that the two take turns on the banks and
 *      on the blitter.
 *   3. Windows moved, sized and closed while a thread draws in them. The
 *      window behind them has to look as before.
 *   4. The desktop in 16 bits a pixel and back, 1 and 2 in each, and once
 *      more while the second process draws.
 *   5. With /D: a DOS window. "@DOSFULL" on port E9h asks the host for
 *      Alt+Enter twice and "exit". After it the screen has to be as before.
 *
 * The log is C:\SCRPAINT.LOG and port E9h. The pictures of the first pass
 * at each depth go to C:\SCR8.BIN and C:\SCR16.BIN: W x H x 24 bits, top
 * down, rows padded to 4 bytes, one after another, and the first four
 * wrong ones to C:\SCRBAD.BIN. With /S the program
 * waits at some places for a picture that the host takes ("@SHOT name"). */
#include <windows.h>

#define W 400
#define H 240
#define PITCH ((W * 3 + 3) & ~3)
#define PEER_Y 270
#define PEER_H 200

struct shared { volatile LONG ready, run, stop, rounds, bad, pause, paused; char what[80]; };
static struct shared *s;
static HANDLE logf;
static int errors;

void *memset(void *p, int c, size_t n)  /* what the compiler makes of ZeroMemory */
{
    for (BYTE *b = p; n--; b++)
        *(volatile BYTE *)b = (BYTE)c;
    return p;
}
static void emit(const char *p)
{
    DWORD n;
    if (logf)
        WriteFile(logf, p, lstrlenA(p), &n, NULL);
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}
static void say(const char *fmt, ...)
{
    char b[400];
    va_list a;
    va_start(a, fmt);
    wvsprintfA(b, fmt, a);
    va_end(a);
    lstrcatA(b, "\r\n");
    emit(b);
}
static void bad(const char *what, int n, DWORD got, DWORD want)
{
    errors++;
    say("SCRPAINT FAIL %s %d: %lx, before %lx", what, n, got, want);
}
static DWORD sum(DWORD v, const BYTE *p, DWORD n)
{
    for (; n--; p++)
        v = (v << 5 | v >> 27) ^ *p;
    return v;
}
static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}
static void settle(DWORD ms)
{
    for (DWORD t = GetTickCount(); GetTickCount() - t < ms; Sleep(10))
        pump();
}

static DWORD seed;
static int rnd(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16 & 0x7FFF) * (DWORD)n >> 15);
}
/* colours that every palette has */
static COLORREF colour(void)
{
    static const COLORREF c[] = { 0x000000, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000, 0xC0C0C0,
                                  0x808080, 0x0000FF, 0x00FF00, 0x00FFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF };
    return c[rnd(16)];
}

/* ------------------------------------------------------------ pictures */

static HDC back, tile_dc;               /* a 24-bit section to read back into, a bitmap like the screen */
static BYTE *bits;
static HBITMAP back_bmp, tile_bmp;
static HGDIOBJ back_old, tile_old;
static BYTE photo[130 * 90 * 3 + 90 * 4];
static BITMAPINFOHEADER bi = { sizeof bi, 130, 90, 1, 24, BI_RGB, 0, 0, 0, 0, 0 };

static void surfaces(HDC dc)            /* again after each change of the mode */
{
    if (back) {
        SelectObject(back, back_old);
        SelectObject(tile_dc, tile_old);
        DeleteObject(back_bmp);
        DeleteObject(tile_bmp);
        DeleteDC(back);
        DeleteDC(tile_dc);
    }
    BITMAPINFOHEADER h = bi;
    h.biWidth = W;
    h.biHeight = -H;
    back = CreateCompatibleDC(dc);
    back_bmp = CreateDIBSection(dc, (BITMAPINFO *)&h, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    back_old = SelectObject(back, back_bmp);
    tile_dc = CreateCompatibleDC(dc);
    tile_bmp = CreateCompatibleBitmap(dc, 128, 96);
    tile_old = SelectObject(tile_dc, tile_bmp);
    seed = 99;
    for (int i = 0; i < 48; i++) {
        RECT r = { i % 8 * 16, i / 8 * 16, i % 8 * 16 + 16, i / 8 * 16 + 16 };
        HBRUSH b = CreateSolidBrush(colour());
        FillRect(tile_dc, &r, b);
        DeleteObject(b);
    }
}
static DWORD read_ms;                   /* what the copies from the screen took */
static DWORD read_back(HDC dc, int w, int h)
{
    DWORD v = 0, t = GetTickCount();
    BitBlt(back, 0, 0, w, h, dc, 0, 0, SRCCOPY);
    GdiFlush();
    read_ms += GetTickCount() - t;
    for (int y = 0; y < h; y++)
        v = sum(v, bits + y * PITCH, (DWORD)w * 3);
    return v;
}

static const char *const names[] = {
    "fill", "copy", "scroll", "invert", "pattern", "from-memory", "to-and-fro", "stretch", "dib", "dib-stretch",
    "lines", "polyline", "wide", "polygon", "flood", "ellipse", "text", "region",
};
#define CASES ((int)(sizeof names / sizeof names[0]))

static void draw(HDC dc, int k, int w, int h)
{
    POINT p[40];
    HBRUSH b;
    HPEN n;
    HGDIOBJ ob, on;
    seed = 5;
    PatBlt(dc, 0, 0, w, h, WHITENESS);
    for (int i = 0; i < 40; i++) {      /* something below all of them */
        RECT r;
        r.left = rnd(w), r.top = rnd(h), r.right = r.left + rnd(90), r.bottom = r.top + rnd(60);
        b = CreateSolidBrush(colour());
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    seed = (DWORD)k + 1;
    for (int i = 0; i < 40; i++)
        p[i].x = rnd(w + 40) - 20, p[i].y = rnd(h + 40) - 20;
    b = CreateSolidBrush(colour());
    n = CreatePen(PS_SOLID, k == 12 ? 5 : 1, colour());
    ob = SelectObject(dc, b);
    on = SelectObject(dc, n);
    switch (k) {
    case 0:
        for (int i = 0; i < 300; i++)
            PatBlt(dc, rnd(w) - 10, rnd(h) - 10, rnd(60) + 1, rnd(40) + 1, i % 3 ? PATCOPY : i & 1 ? WHITENESS : BLACKNESS);
        break;
    case 1:                             /* both ways, onto itself */
        for (int i = 0; i < 120; i++)
            BitBlt(dc, rnd(w / 2), rnd(h / 2), w / 2 + rnd(40), h / 2, dc, rnd(w / 2), rnd(h / 2), SRCCOPY);
        break;
    case 2:
        for (int i = 0; i < 60; i++) {
            RECT r;
            ScrollDC(dc, rnd(9) - 4, rnd(9) - 4, NULL, NULL, NULL, &r);
            FillRect(dc, &r, b);
        }
        break;
    case 3:
        for (int i = 0; i < 60; i++)
            PatBlt(dc, p[i % 40].x, p[i % 40].y, 150, 90, i & 1 ? DSTINVERT : PATINVERT);
        break;
    case 4: {
        static const WORD bitsw[8] = { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 };
        HBITMAP m = CreateBitmap(8, 8, 1, 1, bitsw);
        HBRUSH pb = CreatePatternBrush(m);
        SetBrushOrgEx(dc, 0, 0, NULL);
        SelectObject(dc, pb);
        for (int i = 0; i < 40; i++) {
            SetTextColor(dc, colour());
            SetBkColor(dc, colour());
            PatBlt(dc, p[i].x, p[i].y, 100, 70, PATCOPY);
        }
        SetTextColor(dc, 0);
        SetBkColor(dc, 0xFFFFFF);
        SelectObject(dc, b);
        DeleteObject(pb);
        DeleteObject(m);
        break;
    }
    case 5:
        for (int i = 0; i < 80; i++)
            BitBlt(dc, p[i % 40].x, p[i % 40].y, 128, 96, tile_dc, i % 30, i % 20, i % 4 ? SRCCOPY : SRCINVERT);
        break;
    case 6: {                           /* what menus and carets do: save, draw, put back */
        HDC m = CreateCompatibleDC(dc);
        HBITMAP sb = CreateCompatibleBitmap(dc, 120, 80);
        HGDIOBJ so = SelectObject(m, sb);
        for (int i = 0; i < 40; i++) {
            BitBlt(m, 0, 0, 120, 80, dc, p[i].x, p[i].y, SRCCOPY);
            PatBlt(dc, p[i].x, p[i].y, 120, 80, PATCOPY);
            BitBlt(dc, p[i].x + i % 3, p[i].y, 120, 80, m, 0, 0, SRCCOPY);
        }
        SelectObject(m, so);
        DeleteObject(sb);
        DeleteDC(m);
        break;
    }
    case 7:
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, 0, 0, w, h, tile_dc, 0, 0, 100, 80, SRCCOPY);
        break;
    case 8:
        for (int i = 0; i < 6; i++)
            SetDIBitsToDevice(dc, p[i].x, p[i].y, 130, 90, 0, 0, 0, 90, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        break;
    case 9:
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, w, h, 0, 0, 130, 90, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
        break;
    case 10:
        for (int i = 0; i < 400; i++) {
            MoveToEx(dc, i % w, 0, NULL);
            LineTo(dc, w - i % w, h);
        }
        break;
    case 11: case 12: Polyline(dc, p, 40); break;
    case 13: Polygon(dc, p, 30); break;
    case 14:
        PatBlt(dc, 0, 0, w, h, WHITENESS);
        Polyline(dc, p, 9);
        ExtFloodFill(dc, w / 2, h / 2, GetPixel(dc, w / 2, h / 2), FLOODFILLSURFACE);
        ExtFloodFill(dc, 3, 3, GetPixel(dc, 3, 3), FLOODFILLSURFACE);
        break;
    case 15:
        for (int i = 0; i < 20; i++)
            Ellipse(dc, p[i].x, p[i].y, p[i].x + 120, p[i].y + 80);
        break;
    case 16:
        for (int i = 0; i < 40; i++) {
            SetTextColor(dc, colour());
            SetBkMode(dc, i & 1 ? OPAQUE : TRANSPARENT);
            TextOutA(dc, p[i].x, p[i].y, "The quick brown fox jumps over", 30);
        }
        SetTextColor(dc, 0);
        SetBkMode(dc, OPAQUE);
        break;
    case 17: {
        HRGN c = CreateRectRgn(0, 0, 0, 0);
        for (int i = 0; i < 30; i++) {
            HRGN r = CreateRectRgn(i * 13, i * 5 % 40, i * 13 + 8, h - i * 3 % 50);
            CombineRgn(c, c, r, RGN_OR);
            DeleteObject(r);
        }
        SelectClipRgn(dc, c);
        PatBlt(dc, 0, 0, w, h, PATCOPY);
        BitBlt(dc, 5, 3, w, h, dc, 0, 0, SRCCOPY);
        BitBlt(dc, 40, 40, 128, 96, tile_dc, 0, 0, SRCCOPY);
        SelectClipRgn(dc, NULL);
        DeleteObject(c);
        break;
    }
    }
    SelectObject(dc, ob);
    SelectObject(dc, on);
    DeleteObject(b);
    DeleteObject(n);
}

/* ------------------------------------------------------------- windows */

static LRESULT CALLBACK bg_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {                /* 40 x 40 squares, their colours by their place */
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        for (int y = 0; y < 480; y += 40)
            for (int x = 0; x < 640; x += 40) {
                RECT r = { x, y, x + 40, y + 40 }, i;
                if (!IntersectRect(&i, &r, &ps.rcPaint))
                    continue;
                seed = (DWORD)(x * 7 + y * 131);
                rnd(3);
                HBRUSH b = CreateSolidBrush(colour());
                FillRect(dc, &r, b);
                DeleteObject(b);
                MoveToEx(dc, x, y, NULL);
                LineTo(dc, x + 40, y + 40);
            }
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}
static HWND window(const char *cls, int x, int y, int w, int h)
{
    HWND r = CreateWindowExA(WS_EX_TOPMOST, cls, "", WS_POPUP | WS_VISIBLE, x, y, w, h, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (r)
        UpdateWindow(r);
    return r;
}

/* above the window behind, which a closed window may have made the active one */
static void raise(HWND w)
{
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    pump();
}
/* a picture of the screen from the host (/S); it comes a while later */
static int shots;
static void shot(const char *name)
{
    if (!shots)
        return;
    say("@SHOT %s", name);
    settle(20000);
}

/* the whole screen in quarters */
static void whole(DWORD out[4])
{
    HDC dc = GetDC(NULL);
    for (int i = 0; i < 4; i++) {
        BitBlt(back, 0, 0, 320, 240, dc, i % 2 * 320, i / 2 * 240, SRCCOPY);
        GdiFlush();
        out[i] = 0;
        for (int y = 0; y < 240; y++)
            out[i] = sum(out[i], bits + y * PITCH, 320 * 3);
    }
    ReleaseDC(NULL, dc);
}
static void whole_same(const char *what, const DWORD want[4])
{
    DWORD got[4];
    settle(300);
    whole(got);
    for (int i = 0; i < 4; i++)
        if (got[i] != want[i])
            bad(what, i, got[i], want[i]);
}

/* ScrollDC: what moves, and what it says is to be painted. The lines are
 * to be compared with those of the other system. */
static void scrolls(HDC dc)
{
    static const struct { int dx, dy; RECT s, c; } t[] = {      /* an empty rectangle: NULL */
        { 5, 0, {0, 0, 0, 0}, {0, 0, 0, 0} }, { 0, -7, {0, 0, 0, 0}, {0, 0, 0, 0} }, { 9, 6, {0, 0, 0, 0}, {0, 0, 0, 0} },
        { 10, 0, {20, 30, 220, 130}, {0, 0, 0, 0} }, { -10, 4, {20, 30, 220, 130}, {0, 0, 0, 0} },
        { 0, 12, {20, 30, 220, 130}, {20, 30, 220, 130} }, { 0, -12, {20, 30, 220, 130}, {50, 10, 150, 90} },
        { 30, 20, {0, 0, 0, 0}, {40, 40, 200, 160} }, { 300, 0, {20, 30, 120, 130}, {0, 0, 0, 0} },
        { 0, 40, {20, 30, 120, 60}, {20, 30, 120, 160} }, { 500, 0, {0, 0, 0, 0}, {0, 0, 0, 0} },
        { 0, 0, {20, 30, 120, 60}, {0, 0, 0, 0} }, { 8, 8, {-50, -50, 900, 900}, {0, 0, 0, 0} },
    };
    for (int under = 0; under < 2; under++) {
        HWND o = NULL;
        if (under) {                    /* a window over a part of it */
            o = window("ScrPaintMove", 116, 86, 90, 60);
            pump();
        }
        for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
            for (int again = 0; again < 2; again++) {
                RECT u = { -1, -1, -1, -1 };
                HRGN r = CreateRectRgn(1, 2, 3, 4);
                draw(dc, 0, W, H);
                BOOL ok = ScrollDC(dc, t[i].dx, t[i].dy, IsRectEmpty(&t[i].s) ? NULL : &t[i].s,
                                   IsRectEmpty(&t[i].c) ? NULL : &t[i].c, again ? NULL : r, &u);
                int n = 0;
                DWORD v = 0;
                for (int y = 0; y < H && !again; y += 2)
                    for (int x = 0; x < W; x += 2)
                        if (PtInRegion(r, x, y))
                            n++, v = (v << 5 | v >> 27) ^ (DWORD)(y * W + x);
                /* what is there before it is painted differs with the system */
                HBRUSH white = GetStockObject(WHITE_BRUSH);
                if (again)
                    FillRect(dc, &u, white);
                else
                    FillRgn(dc, r, white);
                say("SCRPAINT ScrollDC %d%s%s: %d update %d %d %d %d, region %d %lx, pixels %lx", i, under ? " covered" : "",
                    again ? " no region" : "", ok, u.left, u.top, u.right, u.bottom, n, v, read_back(dc, W, H));
                DeleteObject(r);
            }
        }
        if (o)
            DestroyWindow(o);
        pump();
    }
}

/* ------------------------------------------------- the second process */

static void peer(void)
{
    HWND w = window("ScrPaint", 16, PEER_Y, W, PEER_H);
    HDC dc = GetDC(w);
    DWORD want[CASES], have = 0;
    surfaces(dc);
    s->ready = 1;
    while (!s->stop) {
        pump();
        if (s->pause) {                 /* the desktop changes: new sums after it */
            if (!s->paused)
                ShowWindow(w, SW_HIDE);
            s->paused = 1;
            Sleep(5);
            have = 0;
            continue;
        }
        if (s->paused) {
            s->paused = 0;
            surfaces(dc);
        }
        if (!s->run) {
            Sleep(2);
            continue;
        }
        raise(w);
        for (int k = 0; k < CASES && !s->stop && !s->pause; k++) {
            draw(dc, k, W, PEER_H);
            DWORD v = read_back(dc, W, PEER_H);
            if (s->pause)
                break;
            if (!(have & 1u << k)) {
                want[k] = v;
                have |= 1u << k;
            } else if (v != want[k]) {
                if (!s->bad)
                    wsprintfA(s->what, "%s: %lx, before %lx", names[k], v, want[k]);
                InterlockedIncrement((LONG *)&s->bad);
            }
            if (have == (1u << CASES) - 1 && s->ready == 1)
                s->ready = 2;           /* all of them have a sum: made with nobody else at work */
        }
        s->rounds++;
        if (s->run == 1)
            s->run = 0;
    }
    ReleaseDC(w, dc);
    DestroyWindow(w);
}
static void peer_check(const char *when)
{
    if (s->bad) {
        errors++;
        say("SCRPAINT FAIL second process, %s: %ld wrong, first %s", when, s->bad, s->what);
        s->bad = 0;
    }
}
static void peer_pause(int on)
{
    s->pause = on;
    for (DWORD t = GetTickCount(); s->paused != on && GetTickCount() - t < 60000; Sleep(5))
        pump();
}
static void peer_reference(void)
{
    LONG r = s->rounds;
    s->run = 1;
    for (DWORD t = GetTickCount(); s->rounds == r && GetTickCount() - t < 120000; Sleep(20))
        pump();
}

/* ------------------------------------------------------------ the main */

static void pass(HDC dc, DWORD want[CASES], const char *what, const char *file)
{
    HANDLE f = NULL;
    DWORD total = GetTickCount(), n, drew = 0, wrote = 0;
    read_ms = 0;
    if (file)
        f = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    for (int k = 0; k < CASES; k++) {
        pump();
        DWORD t = GetTickCount();
        draw(dc, k, W, H);
        t = GetTickCount() - t;
        drew += t;
        DWORD v = read_back(dc, W, H);
        if (file) {
            want[k] = v;
            say("SCRPAINT %s %s %lx %lu ms", what, names[k], v, t);
            t = GetTickCount();
            WriteFile(f, bits, PITCH * H, &n, NULL);
            wrote += GetTickCount() - t;
        } else if (v != want[k]) {
            bad(what, k, v, want[k]);
            static int dumps;
            if (dumps < 4) {            /* the first ones, to look at */
                HANDLE b = CreateFileA("C:\\SCRBAD.BIN", GENERIC_WRITE, 0, NULL, dumps++ ? OPEN_ALWAYS : CREATE_ALWAYS, 0, NULL);
                SetFilePointer(b, 0, NULL, FILE_END);
                WriteFile(b, bits, PITCH * H, &n, NULL);
                CloseHandle(b);
            }
        }
    }
    if (f)
        CloseHandle(f);
    total = GetTickCount() - total;
    say("SCRPAINT %s: %lu ms (drawn in %lu, read back in %lu, written in %lu)", what, total, drew, read_ms, wrote);
}

static volatile LONG quit, drawn;
static HWND volatile target;
static DWORD WINAPI painter(void *arg)
{
    (void)arg;
    for (int k = 0; !quit; k++) {
        HWND w = target;
        if (!w) {
            Sleep(1);
            continue;
        }
        HDC dc = GetDC(w);
        if (dc) {
            SelectObject(dc, GetStockObject(k & 1 ? GRAY_BRUSH : BLACK_BRUSH));
            switch (k % 5) {
            case 0: PatBlt(dc, 0, 0, W, H, PATCOPY); break;
            case 1: StretchDIBits(dc, 0, 0, W, H, 0, 0, 130, 90, photo, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY); break;
            case 2: BitBlt(dc, 9, 5, W, H, dc, 0, 0, SRCCOPY); break;
            case 3: Ellipse(dc, 0, 0, W, H); break;
            case 4: StretchBlt(dc, 0, 0, W, H, tile_dc, 0, 0, 128, 96, SRCCOPY); break;
            }
            ReleaseDC(w, dc);
            drawn++;
        }
    }
    return 0;
}
static void moves(const DWORD want[4], int rounds)
{
    for (int i = 0; i < rounds; i++) {
        HWND w = window("ScrPaintMove", 30 + i * 7 % 200, 20 + i * 11 % 100, 240, 160);
        target = w;
        for (int j = 0; j < 8; j++) {
            Sleep(i % 4 * 5);
            seed = (DWORD)(i * 8 + j + 1);
            rnd(3);
            if (j & 1)
                MoveWindow(w, rnd(400), rnd(300), 100 + rnd(200), 60 + rnd(150), TRUE);
            else
                SetWindowPos(w, NULL, rnd(400), rnd(300), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            pump();
        }
        if (i & 1)
            target = NULL;              /* else it is closed under the thread */
        DestroyWindow(w);
        target = NULL;
        pump();
    }
    whole_same("the screen after windows moved and closed, quarter", want);
}

/* The cursor is part of what is read back on some systems. ShowCursor
 * counts for one thread only, and a mode change puts it in the middle. */
static void park(void)
{
    SetCursorPos(639, 479);
}
static int depth(int bpp)
{
    DEVMODEA m;
    ZeroMemory(&m, sizeof m);
    m.dmSize = sizeof m;
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    m.dmPelsWidth = 640;
    m.dmPelsHeight = 480;
    m.dmBitsPerPel = (DWORD)bpp;
    LONG r = ChangeDisplaySettingsA(&m, 0);
    if (r) {
        errors++;
        say("SCRPAINT FAIL ChangeDisplaySettings %d: %ld", bpp, r);
    }
    settle(500);
    park();
    settle(1000);
    HDC dc = GetDC(NULL);
    int d = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return d;
}
static HGDIOBJ next_object(void)        /* the place the next object gets: the same if none was left */
{
    HGDIOBJ p = CreatePen(PS_SOLID, 1, 1);
    DeleteObject(p);
    return p;
}

static void dos(const DWORD want[4])
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char cmd[] = "C:\\COMMAND.COM";
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, "C:\\", &si, &pi)) {
        errors++;
        say("SCRPAINT FAIL COMMAND.COM: %lu", GetLastError());
        return;
    }
    peer_pause(1);                      /* new sums, and its window as it was */
    peer_pause(0);
    settle(6000);
    emit("@DOSFULL\r\n");               /* the host: Alt+Enter, wait, Alt+Enter, exit */
    s->run = 2;
    DWORD r;
    for (int i = 0; (r = WaitForSingleObject(pi.hProcess, 20)) == WAIT_TIMEOUT && i < 6000; i++)
        pump();
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (r) {
        errors++;
        say("SCRPAINT FAIL the DOS window did not end");
    }
    peer_pause(1);
    s->bad = 0;                         /* it had no screen to read: that is not counted */
    s->run = 0;
    park();
    settle(3000);
    shot("after-dos");
    whole_same("the screen after full-screen DOS, quarter", want);
    peer_pause(0);
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    int with_dos = 0, is_peer = 0;
    for (; *cl; cl++)
        if (cl[0] == '/')
            with_dos |= cl[1] == 'D', is_peer |= cl[1] == 'P', shots |= cl[1] == 'S';
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "ScrPaint");
    s = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096);
    for (int y = 0; y < 90; y++)
        for (int x = 0; x < 130 * 3; x++)
            photo[y * 392 + x] = (BYTE)(x * 2 / 3 / 4 * 4 + y * (x % 3));
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ScrPaint";
    RegisterClassA(&wc);
    wc.lpszClassName = "ScrPaintMove";
    wc.hbrBackground = GetStockObject(LTGRAY_BRUSH);
    RegisterClassA(&wc);
    wc.lpfnWndProc = bg_proc;
    wc.hbrBackground = NULL;
    wc.lpszClassName = "ScrPaintBack";
    RegisterClassA(&wc);
    if (is_peer) {
        peer();
        ExitProcess(0);
    }
    logf = CreateFileA("C:\\SCRPAINT.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);
    park();
    ShowCursor(FALSE);
    HWND bg = window("ScrPaintBack", 0, 0, 640, 480);
    HDC dc = GetDC(bg);
    surfaces(dc);
    settle(2000);
    say("SCRPAINT start, %d bits a pixel", GetDeviceCaps(dc, BITSPIXEL));
    static DWORD want8[CASES], want16[CASES], empty8[4], empty16[4];
    whole(empty8);
    say("SCRPAINT the window behind: %lx %lx %lx %lx", empty8[0], empty8[1], empty8[2], empty8[3]);

    shot("behind");
    HWND w = window("ScrPaint", 16, 16, W, H);
    HDC wdc = GetDC(w);
    pass(wdc, want8, "8", "C:\\SCR8.BIN");
    scrolls(wdc);
    HGDIOBJ first = next_object();
    shot("alone");

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char self[MAX_PATH + 8];
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    GetModuleFileNameA(NULL, self, MAX_PATH);
    lstrcatA(self, " /P");
    if (!CreateProcessA(NULL, self, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        say("SCRPAINT FAIL second process: %lu", GetLastError());
        ExitProcess(1);
    }
    while (!s->ready)
        settle(20);
    peer_reference();
    s->run = 2;
    for (int i = 0; i < 3; i++)
        pass(wdc, want8, "8, next to the second process", NULL);
    s->run = 0;
    say("SCRPAINT the second process drew %ld rounds", s->rounds);
    peer_check("8 bits");

    /* its window gone: nothing but the one behind may be seen again */
    ShowWindow(w, SW_HIDE);
    s->stop = 1;
    WaitForSingleObject(pi.hProcess, 60000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    shot("after-second");
    whole_same("the screen after the second process, quarter", empty8);
    DWORD id;
    HANDLE th = CreateThread(NULL, 0, painter, NULL, 0, &id);
    DWORD t = GetTickCount();
    moves(empty8, 40);
    shot("after-moves");
    say("SCRPAINT moves: %lu ms, %ld drawn", GetTickCount() - t, drawn);

    /* the depths */
    s->stop = 0, s->ready = 0;
    if (!CreateProcessA(NULL, self, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        say("SCRPAINT FAIL second process again: %lu", GetLastError());
    while (!s->ready)
        settle(20);
    for (int i = 0; i < 2; i++) {
        peer_pause(1);
        ShowWindow(w, SW_HIDE);
        int d = depth(16);
        surfaces(dc);
        if (!i)
            shot("depth16");
        whole(empty16);
        raise(w);
        say("SCRPAINT now %d bits a pixel, behind %lx %lx %lx %lx", d, empty16[0], empty16[1], empty16[2], empty16[3]);
        pass(wdc, want16, "16", i ? NULL : "C:\\SCR16.BIN");
        peer_pause(0);
        peer_reference();
        s->run = 2;
        pass(wdc, want16, "16, next to the second process", NULL);
        s->run = 0;
        peer_check("16 bits");
        peer_pause(1);
        d = depth(8);
        surfaces(dc);
        say("SCRPAINT back in %d bits a pixel", d);
        pass(wdc, want8, "8 again", NULL);
        peer_pause(0);
        peer_reference();
        s->run = 2;
        pass(wdc, want8, "8 again, next to the second process", NULL);
        s->run = 0;
        peer_check("8 bits again");
    }

    /* the mode changes under both */
    ShowWindow(w, SW_HIDE);
    s->run = 2;
    for (int i = 0; i < 3; i++) {
        HWND m = window("ScrPaintMove", 50, 40, 300, 200);
        target = m;
        Sleep(50);
        depth(16);
        Sleep(50);
        depth(8);
        target = NULL;
        DestroyWindow(m);
    }
    s->bad = 0;                         /* its sums were of either depth */
    s->stop = 1;
    WaitForSingleObject(pi.hProcess, 60000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    surfaces(dc);
    whole_same("the screen after the mode changed under a drawing, quarter", empty8);
    raise(w);
    pass(wdc, want8, "8 at the end", NULL);

    if (with_dos) {
        ShowWindow(w, SW_HIDE);
        settle(300);
        s->stop = 0, s->ready = 0;
        CreateProcessA(NULL, self, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
        while (!s->ready)
            settle(20);
        dos(empty8);
        s->stop = 1;
        WaitForSingleObject(pi.hProcess, 60000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        raise(w);
        surfaces(dc);
        pass(wdc, want8, "8 after DOS", NULL);
    }
    quit = 1;
    WaitForSingleObject(th, 10000);
    CloseHandle(th);
    HGDIOBJ last = next_object();
    say("SCRPAINT objects: the next one is %lx, before %lx", (DWORD)last, (DWORD)first);
    ReleaseDC(w, wdc);
    DestroyWindow(w);
    ReleaseDC(bg, dc);
    DestroyWindow(bg);
    ShowCursor(TRUE);
    say("SCRPAINT done: %s, %d errors", errors ? "FAIL" : "PASS", errors);
    ExitProcess(errors != 0);
}
