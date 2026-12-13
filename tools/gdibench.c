/* GDIBENCH.EXE: GDI batches for a quiet 640x480x16 benchmark desktop.
 * Run in a disposable VM with RDTSC. See docs/BENCH.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef unsigned long long u64;

static u64 ticks(void)
{
    unsigned lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    return ((u64)hi << 32) | lo;
}

static HANDLE file;

static void report(const char *s)
{
    DWORD n = 0, written;
    while (s[n])
        n++;
    if (!WriteFile(file, s, n, &written, NULL) || written != n || !FlushFileBuffers(file))
        ExitProcess(2);
}

static void finish(int ok)
{
    report(ok ? "DONE\r\n" : "FAIL\r\n");
    CloseHandle(file);
    ExitProcess(!ok);
}

static HDC scr, a, b;
static const char text[] = "Win98rw  Test 1234";
static const struct { const char *name; int n; } tests[] = {
    { "fill", 120 }, { "copy", 80 }, { "stretch", 8 }, { "text", 100 },
    { "line", 150 }, { "screenfill", 50 }, { "screencopy", 30 }, { "upload", 40 }
};

static int operation(int op, int i)
{
    int x = 4 + (i & 15), y = 4 + (i & 31);
    switch (op) {
    case 0: return PatBlt(a, x, y, 160, 100, PATCOPY);
    case 1: return BitBlt(a, x, y, 160, 100, b, 0, 0, SRCCOPY);
    case 2: return StretchBlt(a, x, y, 160, 100, b, 0, 0, 80, 50, SRCCOPY);
    case 3: return TextOutA(a, x, y, text, sizeof(text) - 1);
    case 4: return MoveToEx(a, x, y, NULL) && LineTo(a, 180, 116 - y);
    case 5: return PatBlt(scr, x, y, 160, 100, PATCOPY);
    case 6: return BitBlt(scr, x, y, 160, 100, scr, 220, 10, SRCCOPY);
    default: return BitBlt(scr, x, y, 160, 100, b, 0, 0, SRCCOPY);
    }
}

void entry(void)
{
    char buf[200];
    Sleep(1500);
    file = CreateFileA("C:\\GDIB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        ExitProcess(2);
    scr = GetDC(NULL);
    if (!scr)
        finish(0);
    int x = GetDeviceCaps(scr, HORZRES), y = GetDeviceCaps(scr, VERTRES), depth = GetDeviceCaps(scr, BITSPIXEL);
    wsprintfA(buf, "GDIB mode %d %d %d\r\n", x, y, depth);
    report(buf);
    if (x != 640 || y != 480 || depth != 16)
        finish(0);
    a = CreateCompatibleDC(scr);
    b = CreateCompatibleDC(scr);
    HBITMAP ma = CreateCompatibleBitmap(scr, 240, 160), mb = CreateCompatibleBitmap(scr, 240, 160);
    HBRUSH br = CreateSolidBrush(RGB(196, 48, 24));
    if (!ma || !mb || !br || !a || !b)
        finish(0);
    HGDIOBJ olda = SelectObject(a, ma), oldb = SelectObject(b, mb);
    HGDIOBJ oldbrush = SelectObject(scr, br);
    SelectObject(a, br);
    SelectObject(a, GetStockObject(SYSTEM_FONT));
    SetTextColor(a, RGB(0, 32, 96));
    if (!PatBlt(b, 0, 0, 240, 160, WHITENESS) || !PatBlt(b, 0, 0, 64, 32, BLACKNESS) ||
        !BitBlt(scr, 220, 10, 160, 100, b, 0, 0, SRCCOPY))
        finish(0);
    for (unsigned op = 0; op < sizeof(tests) / sizeof(tests[0]); op++) {
        int n = tests[op].n;
        for (int j = -1; j < 7; j++) {
            int ok = 1;
            u64 start = ticks();
            for (int i = 0; i < (j < 0 ? 3 : n); i++)
                ok &= !!operation(op, i);
            u64 dt = ticks() - start;
            if (!ok || dt > 0xffffffffu)
                finish(0);
            if (j >= 0) {
                wsprintfA(buf, "GDIB %s %d %d %u\r\n", tests[op].name, j, n, (DWORD)dt);
                report(buf);
            }
        }
        HDC dc = op < 5 ? a : scr;
        int xx = 4 + ((n - 1) & 15), yy = 4 + ((n - 1) & 31);
        COLORREF color = GetPixel(dc, xx + 3, yy + 3), other = GetPixel(dc, xx + 145, yy + 86);
        wsprintfA(buf, "CHECK %s %x %x\r\n", tests[op].name, color, other);
        report(buf);
        if (color == CLR_INVALID || other == CLR_INVALID)
            finish(0);
    }
    SelectObject(scr, oldbrush);
    ReleaseDC(NULL, scr);
    SelectObject(a, olda);
    SelectObject(b, oldb);
    DeleteDC(a);
    DeleteDC(b);
    DeleteObject(ma);
    DeleteObject(mb);
    DeleteObject(br);
    finish(1);
}
