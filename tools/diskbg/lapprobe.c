/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What W98BENCH (docs/BENCH.md, "On a real laptop") found slower than on
 * Windows 98, on its own: waking another thread, reading the clock, text
 * by TextOut with and without its background, a picture in memory and a
 * scroll. Microseconds each, the least of three rounds. Run through
 * scripts/wndgap.sh with PROBE=LAPPROBE, on Windows 98 SE from StartUp.
 * With PHASE each line is a phase of tools/qprof, counted from 1. */
#include <windows.h>
#include "opphase.h"

static HDC dc;
static HANDLE ping, pong, both;
static volatile int stop_thread;
static BYTE *bits;
static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } dib;

static DWORD WINAPI answers(void *p)
{
    (void)p;
    for (;;) {
        WaitForSingleObject(ping, INFINITE);
        if (stop_thread)
            return 0;
        SetEvent(pong);
    }
}

static void wake(void)
{
    SetEvent(ping);
    WaitForSingleObject(pong, 5000);
}
static void own(void)
{
    SetEvent(both);
    WaitForSingleObject(both, INFINITE);
}
static void qpc(void) { LARGE_INTEGER c; QueryPerformanceCounter(&c); }
static void ticks(void) { GetTickCount(); }

static const char line62[] = "The quick brown fox jumps over the lazy dog 0123456789 (times)";
static void lines(void)
{
    for (int i = 0; i < 20; i++)
        TextOutA(dc, 8, 8 + i * 20, line62, sizeof line62 - 1);
}
static void short_text(void) { TextOutA(dc, 8, 8, "OK", 2); }
static void picture(void)
{
    bits[100] ^= 1;
    SetDIBitsToDevice(dc, 160, 100, 320, 200, 0, 0, 0, 200, bits, (BITMAPINFO *)&dib, DIB_RGB_COLORS);
}
static void zoom(void)
{
    bits[100] ^= 1;
    StretchDIBits(dc, 0, 40, 640, 400, 0, 0, 320, 200, bits, (BITMAPINFO *)&dib, DIB_RGB_COLORS, SRCCOPY);
}
static void scroll(void) { BitBlt(dc, 0, 0, 640, 464, dc, 0, 16, SRCCOPY); }

static int phases;
static void run(const char *name, void (*fn)(void), int n)
{
    LARGE_INTEGER a, b, f;
    char line[120];
    DWORD best = ~0u;
    QueryPerformanceFrequency(&f);
    fn();
    phases++;
    for (int k = 0; k < 3; k++) {
        QueryPerformanceCounter(&a);
        phase(phases);
        for (int i = 0; i < n; i++)
            fn();
        phase(0);
        QueryPerformanceCounter(&b);
        DWORD d = (DWORD)(b.QuadPart - a.QuadPart);
        best = d < best ? d : best;
    }
    wsprintfA(line, "LAPPROBE %s ns=%d\r\n", name, MulDiv(MulDiv(best, 1000000, f.LowPart), 1000, n));
    debug_out(line);
}

void WINAPI start(void)
{
    DWORD id;
    MSG m;
    char line[80];
    bits = VirtualAlloc(NULL, 64000, MEM_COMMIT, PAGE_READWRITE);
    dib.h.biSize = sizeof dib.h;
    dib.h.biWidth = 320;
    dib.h.biHeight = 200;
    dib.h.biPlanes = 1;
    dib.h.biBitCount = 8;
    for (int i = 0; i < 256; i++) {
        dib.c[i].rgbRed = (BYTE)i;
        dib.c[i].rgbGreen = (BYTE)(255 - i);
        dib.c[i].rgbBlue = (BYTE)(i * 3);
    }
    for (int i = 0; i < 64000; i++)
        bits[i] = (BYTE)(i % 320 + i / 320);
#ifndef PHASE
    Sleep(4000);                                /* the desktop is up */
#endif
    ping = CreateEventA(NULL, FALSE, FALSE, NULL);
    pong = CreateEventA(NULL, FALSE, FALSE, NULL);
    both = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE t = CreateThread(NULL, 0, answers, NULL, 0, &id);
    run("wake", wake, 2000);
    run("own-event", own, 2000);
    stop_thread = 1;
    SetEvent(ping);
    WaitForSingleObject(t, INFINITE);
    run("counter", qpc, 5000);
    run("ticks", ticks, 5000);

    HWND h = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
    UpdateWindow(h);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    dc = GetDC(h);
    wsprintfA(line, "LAPPROBE screen %dx%d bpp=%d\r\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), GetDeviceCaps(dc, BITSPIXEL));
    debug_out(line);
    HFONT arial = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                              DEFAULT_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    for (int k = 0; k < 6; k++) {
        static const char *const name[] = { "text-fixed", "text-arial", "text-gui", "clear-fixed", "clear-arial", "clear-gui" };
        SelectObject(dc, k % 3 == 1 ? (HGDIOBJ)arial : GetStockObject(k % 3 ? DEFAULT_GUI_FONT : ANSI_FIXED_FONT));
        SetBkMode(dc, k < 3 ? OPAQUE : TRANSPARENT);
        run(name[k], lines, 10);
    }
    SetBkMode(dc, OPAQUE);
    run("text-ok", short_text, 500);
    run("picture", picture, 10);
    run("zoom", zoom, 5);
    run("scroll", scroll, 20);
    debug_out("LAPPROBE done\r\n");
    ExitProcess(0);
}
