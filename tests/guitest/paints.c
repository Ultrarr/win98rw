/* SPDX-License-Identifier: GPL-2.0-or-later
 * Drawing while other threads take the CPU whenever they may (H08d): a
 * loop of drawing calls, pictures drawn in parts, DCs, bitmaps and windows
 * that go while they are drawn on. PAINTTEST.EXE (PAINTS_MAIN) is only
 * these, for Windows 98 too, where GUITEST does not load. */
#include "guitest.h"

#define W 200                           /* what is drawn on */
#define H 120
#define PW 260                          /* the picture */
#define PH 150

static volatile LONG spun, stop;
static DWORD photo[PW * PH];            /* 32 bits a pixel, bottom up */
static BYTE photo24[(PW * 3 + 3) / 4 * 4 * PH], photo8[(PW + 3) / 4 * 4 * PH];
static struct dib { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi32, bi24, bi8;

static DWORD WINAPI spinner(void *arg)
{
    (void)arg;
    while (!stop)
        if (!(++spun & 0xFFF))
            Sleep(0);
    return 0;
}
static DWORD WINAPI waker(void *arg)
{
    (void)arg;
    while (!stop)
        Sleep(1);
    return 0;
}

static void header(BITMAPINFOHEADER *h, int bpp)
{
    h->biSize = sizeof *h;
    h->biWidth = PW;
    h->biHeight = PH;
    h->biPlanes = 1;
    h->biBitCount = (WORD)bpp;
}

static void make_photo(void)
{
    header(&bi32.h, 32);
    header(&bi24.h, 24);
    header(&bi8.h, 8);
    for (int i = 0; i < 256; i++) {
        bi8.c[i].rgbRed = (BYTE)i;
        bi8.c[i].rgbGreen = (BYTE)(i * 7);
        bi8.c[i].rgbBlue = (BYTE)(255 - i);
    }
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            /* no white and no black in it */
            BYTE r = (BYTE)(20 + x % 200), g = (BYTE)(20 + y), b = (BYTE)(30 + (x * y) % 190);
            BYTE *p = photo24 + y * ((PW * 3 + 3) / 4 * 4) + x * 3;
            photo[y * PW + x] = (DWORD)r << 16 | (DWORD)g << 8 | b;
            p[0] = b, p[1] = g, p[2] = r;
            photo8[y * ((PW + 3) / 4 * 4) + x] = (BYTE)(x + y);
        }
}

static DWORD sum(DWORD s, const void *p, DWORD n)
{
    for (const BYTE *b = p; n--; b++)
        s = (s << 5 | s >> 27) ^ *b;
    return s;
}

/* a DIB section of W x H and its bits */
static HBITMAP section(HDC dc, int bpp, BYTE **bits)
{
    struct dib b = bi8;
    b.h.biWidth = W;
    b.h.biHeight = -H;
    b.h.biBitCount = (WORD)bpp;
    return CreateDIBSection(dc, (BITMAPINFO *)&b, DIB_RGB_COLORS, (void **)bits, NULL, 0);
}

/* every way a picture is drawn in parts, onto a surface of bpp bits, one
 * sum for each; clip: through a region of many rectangles */
#define CASES 13
static void draw_all(HDC screen, int bpp, HRGN clip, DWORD out[CASES])
{
    BYTE *bits, *from;
    HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
    HBITMAP bmp = section(screen, bpp, &bits), pic = section(screen, 24, &from);
    if (!dc || !src || !bmp || !pic)
        fail(247, "bitmaps to draw on");
    HGDIOBJ od = SelectObject(dc, bmp), os = SelectObject(src, pic);
    DWORD size = (DWORD)((W * bpp + 31) / 32 * 4 * H);
    StretchDIBits(src, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY);
    for (int k = 0; k < CASES; k++) {
        int r;
        PatBlt(dc, 0, 0, W, H, WHITENESS);
        SelectClipRgn(dc, clip);
        SetStretchBltMode(dc, k == 3 ? BLACKONWHITE : COLORONCOLOR);
        switch (k) {
        case 0: r = StretchDIBits(dc, 0, 0, W, H, 0, 0, PW, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS, SRCCOPY); break;
        case 1: r = StretchDIBits(dc, W, H, -W, -H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY); break;
        case 2: r = StretchDIBits(dc, 5, -20, W * 2, H * 2, 9, 7, 90, 80, photo8, (BITMAPINFO *)&bi8, DIB_RGB_COLORS, SRCINVERT); break;
        case 3: r = StretchDIBits(dc, 3, 3, 70, 50, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY); break;
        case 4: r = SetDIBitsToDevice(dc, 2, 3, W, H, 10, 10, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS); break;
        case 5: r = SetDIBitsToDevice(dc, 0, 0, PW, PH, 0, 0, 40, 60, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS); break;
        case 6: r = StretchBlt(dc, 0, 0, W, H, src, 20, 20, 90, 70, SRCCOPY); break;
        case 7: r = StretchBlt(dc, W, 0, -W, H, src, 0, 0, W, H, SRCPAINT); break;
        case 8: r = BitBlt(dc, 4, 5, W, H, src, 0, 0, SRCCOPY); break;
        case 9: r = BitBlt(dc, 0, 0, W, H, src, 0, 0, 0x00B8074A); break;
        default: r = 1; break;
        }
        if (k >= 10) {
            HBITMAP b;
            BITMAPINFOHEADER h = bi24.h;
            SelectClipRgn(dc, NULL);
            if (k == 10) {              /* SetDIBits, and back with GetDIBits */
                b = CreateCompatibleBitmap(screen, PW, PH);
                r = SetDIBits(screen, b, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS) == PH;
            } else {
                b = CreateDIBitmap(screen, k == 11 ? &bi24.h : &bi8.h, CBM_INIT, k == 11 ? photo24 : photo8,
                                   k == 11 ? (BITMAPINFO *)&bi24 : (BITMAPINFO *)&bi8, DIB_RGB_COLORS);
            }
            void *m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof photo24);
            r = r && b && m && GetDIBits(screen, b, 0, PH, m, (BITMAPINFO *)&h, DIB_RGB_COLORS) == PH;
            out[k] = m ? sum(0, m, sizeof photo24) : 0;
            HeapFree(GetProcessHeap(), 0, m);
            DeleteObject(b);
        } else {
            GdiFlush();
            out[k] = sum(0, bits, size);
        }
        SelectClipRgn(dc, NULL);
        if (!r) {
            char b[100];
            wsprintfA(b, "drawing %d at %d bits a pixel", k, bpp);
            fail(247, b);
        }
    }
    SelectObject(dc, od);
    SelectObject(src, os);
    DeleteDC(dc);
    DeleteDC(src);
    DeleteObject(bmp);
    DeleteObject(pic);
}

/* ------------------------------ what goes while a thread draws on it */

static HANDLE go, done;
static HDC volatile job_dc, job_src;
static HBITMAP volatile job_bmp;
static volatile LONG job;
static DWORD WINAPI painter(void *arg)
{
    (void)arg;
    for (;;) {
        WaitForSingleObject(go, INFINITE);
        switch (job) {
        case 0:
            return 0;
        case 1:
            StretchDIBits(job_dc, 0, 0, W, H, 0, 0, PW, PH, photo, (BITMAPINFO *)&bi32, DIB_RGB_COLORS, SRCCOPY);
            break;
        case 2:
            StretchBlt(job_dc, 0, 0, W, H, job_src, 0, 0, W / 2, H / 2, SRCCOPY);
            break;
        case 3:
            SetDIBits(job_dc, job_bmp, 0, PH, photo24, (BITMAPINFO *)&bi24, DIB_RGB_COLORS);
            break;
        case 4: {
            static BYTE back[sizeof photo24];
            BITMAPINFOHEADER h = bi24.h;
            GetDIBits(job_dc, job_bmp, 0, PH, back, (BITMAPINFO *)&h, DIB_RGB_COLORS);
            break;
        }
        }
        SetEvent(done);
    }
}

static void paint_wait(void)
{
    if (WaitForSingleObject(done, 20000))
        fail(248, "a drawing call does not come back");
}

static HBITMAP blank(HDC screen, HDC dc, HGDIOBJ *old)
{
    HBITMAP b = CreateCompatibleBitmap(screen, PW, PH);
    HGDIOBJ o = SelectObject(dc, b);
    if (old)
        *old = o;
    PatBlt(dc, 0, 0, PW, PH, WHITENESS);
    return b;
}

/* the pixels of a W x H area that are not white */
static int coloured(HDC dc)
{
    int n = 0;
    for (int y = 0; y < H; y += 3)
        for (int x = 0; x < W; x += 3)
            n += GetPixel(dc, x, y) != RGB(255, 255, 255);
    return n;
}

static void test_deleted(HDC screen)
{
    int inside = 0, again = 0;
    char b[200];
    for (int round = 0; round < 48; round++) {
        HGDIOBJ old, old2;
        HDC dc = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
        HBITMAP bmp = blank(screen, dc, &old), from = blank(screen, src, &old2);
        int how = round & 3;
        if (how == 3) {                 /* a bitmap that no DC holds */
            SelectObject(dc, old);
            job_dc = screen;
        } else {
            job_dc = dc;
        }
        job_src = src;
        job_bmp = bmp;
        job = how == 0 ? 1 : how == 1 ? 1 : how == 2 ? 2 : round & 4 ? 3 : 4;
        ResetEvent(done);
        SetEvent(go);
        Sleep(1 + round / 4 % 3);
        inside += WaitForSingleObject(done, 0) == WAIT_TIMEOUT;
        HDC dc2 = NULL;
        HBITMAP other;
        HGDIOBJ old3 = NULL;
        int all = (H + 2) / 3 * ((W + 2) / 3), n;
        if (how == 0) {                 /* another bitmap is selected */
            dc2 = dc;
            other = CreateCompatibleBitmap(screen, PW, PH);
            HDC t = CreateCompatibleDC(screen);
            HGDIOBJ o = SelectObject(t, other);
            PatBlt(t, 0, 0, PW, PH, WHITENESS);
            SelectObject(t, o);
            DeleteDC(t);
            SelectObject(dc, other);
        } else {                        /* it goes, and others take its place */
            DeleteDC(how == 2 ? src : dc);
            DeleteObject(how == 2 ? from : bmp);
            dc2 = CreateCompatibleDC(screen);
            again += dc2 == (how == 2 ? src : dc);
            other = blank(screen, dc2, &old3);
        }
        paint_wait();
        /* a call that came first drew on the old one; one that came late
         * found the new one in its place and drew all of it */
        n = coloured(dc2);
        if (n && n != all) {
            wsprintfA(b, "a drawing call went on on another object (round %d, %d of %d)", round, n, all);
            fail(248, b);
        }
        if (how == 0) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteObject(other);
            DeleteDC(dc);
        } else {
            SelectObject(dc2, old3);
            DeleteObject(other);
            DeleteDC(dc2);
            if (how == 2) {
                SelectObject(dc, old);
                DeleteDC(dc);
                DeleteObject(bmp);
            }
        }
        if (how != 2) {
            SelectObject(src, old2);
            DeleteDC(src);
            DeleteObject(from);
        }
    }
    wsprintfA(b, "paints: an object went inside a call %d times of 48, its handle came back %d times", inside, again);
    note(b);
}

/* a window is moved, sized and closed while a thread draws in it, below
 * another one that must stay as it is */
static void test_windows(HDC screen)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    HWND top = CreateWindowExA(WS_EX_TOPMOST, "GuiTestPaint", NULL, WS_POPUP | WS_VISIBLE, 60, 60, W, H, NULL, NULL, inst, NULL);
    HDC tdc = GetDC(top);
    int inside = 0;
    char b[200];
    if (!top || !tdc)
        fail(249, "the window on top");
    PatBlt(tdc, 0, 0, W, H, WHITENESS);
    for (int round = 0; round < 24; round++) {
        HWND w = CreateWindowExA(0, "GuiTestPaint", NULL, WS_POPUP | WS_VISIBLE, 20 + round, 30, W, H, NULL, NULL, inst, NULL);
        UpdateWindow(w);
        HDC dc = GetDC(w);
        job_dc = dc;
        job = 1;
        ResetEvent(done);
        SetEvent(go);
        Sleep(1);
        inside += WaitForSingleObject(done, 0) == WAIT_TIMEOUT;
        MoveWindow(w, 100, 90 - round, W + round, H, TRUE);
        Sleep(1);
        SetWindowPos(w, NULL, 0, 0, W / 2, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (round & 1)                  /* else it closes when the call is over */
            Sleep(1);
        else
            paint_wait();
        ReleaseDC(w, dc);
        DestroyWindow(w);
        if (round & 1)
            paint_wait();
        pump();
        GdiFlush();
        int n = coloured(tdc);
        if (n) {
            wsprintfA(b, "a window below another drew over it (round %d, %d)", round, n);
            fail(249, b);
        }
    }
    ReleaseDC(top, tdc);
    DestroyWindow(top);
    (void)screen;
    wsprintfA(b, "paints: a window moved inside a call %d times of 24", inside);
    note(b);
}

void test_paints(void)
{
    char b[300];
    WNDCLASSA wc = { 0, DefWindowProcA, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "GuiTestPaint" };
    if (!RegisterClassA(&wc))
        fail(246, "register the class of the paints");
    make_photo();
    HDC screen = GetDC(NULL);
    HRGN clip = CreateRectRgn(0, 0, 0, 0);
    for (int i = 0; i < 30; i++) {      /* rectangles that begin and end on different rows */
        HRGN r = CreateRectRgn(i * 7, i * 5 % 40, i * 7 + 4, H - i * 3 % 50);
        CombineRgn(clip, clip, r, RGN_OR);
        DeleteObject(r);
    }
    static const int depths[] = { 8, 16, 24, 32 };
    DWORD want[8][CASES], got[CASES], id;
    for (int i = 0; i < 8; i++)
        draw_all(screen, depths[i / 2], i & 1 ? clip : NULL, want[i]);
    wsprintfA(b, "paints: the pictures' sum %lx", sum(0, want, sizeof want));   /* to compare two builds */
    note(b);

    HANDLE spin = CreateThread(NULL, 0, spinner, NULL, 0, &id), wake = CreateThread(NULL, 0, waker, NULL, 0, &id);
    SetThreadPriority(wake, THREAD_PRIORITY_TIME_CRITICAL);

    /* a program that only draws: the computing thread gets its quanta */
    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ old;
    HBITMAP bmp = blank(screen, mem, &old);
    DWORD t = GetTickCount();
    LONG last = spun;
    int turns = 0;
    while (GetTickCount() - t < 1000) {
        Rectangle(mem, 0, 0, PW, PH);
        turns += spun != last;
        last = spun;
    }
    if (turns < 3) {
        wsprintfA(b, "a thread that only draws let others run %d times in a second", turns);
        fail(246, b);
    }
    wsprintfA(b, "paints: others ran %d times in a second", turns);
    note(b);

    /* the same pixels with others in between */
    for (int i = 0; i < 8; i++) {
        draw_all(screen, depths[i / 2], i & 1 ? clip : NULL, got);
        for (int k = 0; k < CASES; k++)
            if (got[k] != want[i][k]) {
                wsprintfA(b, "drawing %d at %d bits a pixel%s: %lx, alone %lx", k, depths[i / 2], i & 1 ? ", clipped" : "",
                          got[k], want[i][k]);
                fail(247, b);
            }
    }
    wsprintfA(b, "paints: %d pictures as alone", 8 * CASES);
    note(b);

    go = CreateEventA(NULL, FALSE, FALSE, NULL);
    done = CreateEventA(NULL, TRUE, FALSE, NULL);
    HANDLE th = CreateThread(NULL, 0, painter, NULL, 0, &id);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HPEN first = CreatePen(PS_SOLID, 1, 1);
    DeleteObject(first);
    test_deleted(screen);
    test_windows(screen);
    HPEN p = CreatePen(PS_SOLID, 1, 1);
    DeleteObject(p);
#ifndef PAINTS_MAIN                     /* our handles: the lowest free one comes first */
    if (p != first) {
        wsprintfA(b, "GDI objects are left (%lx, before %lx)", (DWORD)p, (DWORD)first);
        fail(248, b);
    }
#endif
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    job = 0;
    SetEvent(go);
    stop = 1;
    if (WaitForSingleObject(th, 5000) || WaitForSingleObject(spin, 5000) || WaitForSingleObject(wake, 5000))
        fail(249, "the busy threads' end");
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(bmp);
    DeleteObject(clip);
    ReleaseDC(NULL, screen);
    CloseHandle(th);
    CloseHandle(spin);
    CloseHandle(wake);
    CloseHandle(go);
    CloseHandle(done);
    UnregisterClassA("GuiTestPaint", wc.hInstance);
}

#ifdef PAINTS_MAIN
static void say(const char *a, const char *b)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
    if (b)
        say(b, NULL);
}
void note(const char *what) { say("PAINTTEST ", what); say("\r\n", NULL); }
void fail(int n, const char *what)
{
    say("PAINTTEST FAIL: ", what);
    say("\r\n", NULL);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}
void WINAPI start(void)
{
    test_paints();
    note("done");
    ExitProcess(0);
}
#endif
