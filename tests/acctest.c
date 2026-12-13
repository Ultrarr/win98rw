/* ACCTEST.EXE - our chip drivers' 2D accelerator (GDI32's W98RW_DispAccel,
 * w32/gdi32/accel.c and the chip files), on any desktop depth:
 *   - at 8, 16, 24 and 32 bits per pixel, as far as the chip says it can:
 *     random fills, copies (overlapping in both directions) and copies
 *     with a source colour key in memory below the screen's, each checked
 *     against the same drawing done by the CPU, and nothing drawn outside
 *     the rectangles;
 *   - GDI's own fills and screen to screen copies, which go through it;
 *   - the hardware cursor, shown for scripts/cursorshot.py.
 * "ACCTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../w32/lib/w98disp.h"

static int check_no;

void *memcpy(void *d, const void *s, size_t n);
void *memcpy(void *d, const void *s, size_t n)
{
    char *p = d;
    const char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "ACCTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

static unsigned seed = 12345;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; }

#define PITCH 1024u
#define ROWS 128
#define AREA (PITCH * ROWS)
/* rectangles stay inside rows 8-119 and the first 960 bytes of a row:
 * the rest is a border nothing may touch */
#define TOP 8
#define BOTTOM 120
#define RIGHT 960

static const struct w98rw_accel *acc;
static BYTE *card, ref[AREA], tmp[AREA];

static DWORD pix(const BYTE *p, int bypp)
{
    DWORD v = 0;
    for (int i = 0; i < bypp; i++)
        v |= (DWORD)p[i] << (8 * i);
    return v;
}

static void put(BYTE *p, int bypp, DWORD v)
{
    for (int i = 0; i < bypp; i++)
        p[i] = (BYTE)(v >> (8 * i));
}

static void compare(const char *what, int bypp, int op)
{
    acc->sync();
    for (DWORD i = 0; i < AREA; i++)
        if (card[i] != ref[i]) {
            CHECK(0, "%s at %d bpp, operation %d: byte %u (row %u, byte %u) is %02x, want %02x", what, bypp * 8, op,
                  i, i / PITCH, i % PITCH, card[i], ref[i]);
        }
}

static void rect(int bypp, int *x, int *y, int *w, int *h)
{
    int maxw = RIGHT / bypp;
    *w = 1 + (int)rnd(rnd(4) ? 64 : (unsigned)maxw);
    *h = 1 + (int)rnd(rnd(4) ? 16 : 64);
    *x = (int)rnd((unsigned)(maxw - *w + 1));
    *y = TOP + (int)rnd((unsigned)(BOTTOM - TOP - *h + 1));
}

static DWORD off_of(DWORD base, int bypp, int x, int y) { return base + (DWORD)y * PITCH + (DWORD)(x * bypp); }

static void depth(DWORD base, int bypp)
{
    DWORD bit = 1u << bypp, mask = bypp == 4 ? 0xFFFFFFFFu : (1u << (8 * bypp)) - 1;
    if (!(acc->copy_bpp & bit) && !(acc->fill_bpp & bit))
        return;
    for (DWORD i = 0; i < AREA; i++)
        ref[i] = (BYTE)rnd(256);
    acc->sync();
    CopyMemory(card, ref, AREA);
    int fills = 0, copies = 0, keyed = 0, refused = 0;
    for (int op = 0; op < 300; op++) {
        int kind = (int)rnd(3), x, y, w, h;
        rect(bypp, &x, &y, &w, &h);
        if (kind == 0 && (acc->fill_bpp & bit)) {
            DWORD c = (seed ^ (seed >> 11)) & mask;
            if (!acc->fill(off_of(base, bypp, x, y), PITCH, bypp, w, h, c)) {
                refused++;
                continue;
            }
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++)
                    put(ref + (y + j) * PITCH + (x + i) * bypp, bypp, c);
            fills++;
            compare("fill", bypp, op);
            continue;
        }
        if (!(acc->copy_bpp & bit))
            continue;
        int key = kind == 2 && (acc->srckey_bpp & bit);
        int sx, sy;
        if (!key && rnd(2)) {           /* overlapping: a few pixels away */
            sx = x + (int)rnd(9) - 4;
            sy = y + (int)rnd(9) - 4;
            if (sx < 0 || sy < TOP || (sx + w) * bypp > (int)RIGHT || sy + h > BOTTOM)
                continue;
        } else {
            int sw, sh;
            rect(bypp, &sx, &sy, &sw, &sh);
            if ((sx + w) * bypp > (int)RIGHT || sy + h > BOTTOM)
                continue;
            if (key && sx < x + w && x < sx + w && sy < y + h && y < sy + h)
                continue;               /* keyed copies do not overlap */
        }
        DWORD k = 0;
        if (key) {                      /* about a third of the source becomes the key */
            k = pix(ref + sy * PITCH + sx * bypp, bypp);
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++)
                    if (!rnd(3)) {
                        put(ref + (sy + j) * PITCH + (sx + i) * bypp, bypp, k);
                        put(card + (sy + j) * PITCH + (sx + i) * bypp, bypp, k);
                    }
        }
        if (!acc->copy(off_of(base, bypp, x, y), PITCH, off_of(base, bypp, sx, sy), PITCH, bypp, w, h,
                       key ? W98RW_ACCEL_SRCKEY : 0, k)) {
            refused++;
            continue;
        }
        for (int j = 0; j < h; j++)
            CopyMemory(tmp + j * PITCH, ref + (sy + j) * PITCH + sx * bypp, (DWORD)(w * bypp));
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                DWORD v = pix(tmp + j * PITCH + i * bypp, bypp);
                if (!key || v != k)
                    put(ref + (y + j) * PITCH + (x + i) * bypp, bypp, v);
            }
        if (key)
            keyed++;
        else
            copies++;
        compare(key ? "keyed copy" : "copy", bypp, op);
    }
    note("%d bpp: %d fills, %d copies, %d keyed copies, %d refused", bypp * 8, fills, copies, keyed, refused);
    CHECK(!(acc->fill_bpp & bit) || fills > 20, "too few fills at %d bpp", bypp * 8);
    CHECK(!(acc->copy_bpp & bit) || copies > 20, "too few copies at %d bpp", bypp * 8);
    CHECK(!(acc->srckey_bpp & bit) || keyed > 10, "too few keyed copies at %d bpp", bypp * 8);
}

/* GDI's fills and screen to screen copies on the desktop, whatever its depth */
static void gdi(void)
{
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    RECT r = { 40, 40, 140, 90 };
    COLORREF want = GetNearestColor(dc, RGB(0, 128, 255));
    HBRUSH b = CreateSolidBrush(want);
    FillRect(dc, &r, b);
    DeleteObject(b);
    CHECK(GetPixel(dc, 40, 40) == want && GetPixel(dc, 139, 89) == want && GetPixel(dc, 90, 60) == want,
          "GDI fill: %06x, want %06x", (unsigned)GetPixel(dc, 90, 60), (unsigned)want);
    SetPixel(dc, 41, 41, RGB(255, 255, 255));
    COLORREF white = GetPixel(dc, 41, 41);
    BitBlt(dc, 200, 120, 100, 50, dc, 40, 40, SRCCOPY);
    CHECK(GetPixel(dc, 201, 121) == white && GetPixel(dc, 200, 120) == want && GetPixel(dc, 299, 169) == want,
          "GDI copy: %06x", (unsigned)GetPixel(dc, 200, 120));
    BitBlt(dc, 43, 42, 100, 50, dc, 40, 40, SRCCOPY);       /* overlapping, to the right and down */
    CHECK(GetPixel(dc, 44, 43) == white && GetPixel(dc, 142, 91) == want, "GDI overlapping copy");
    ReleaseDC(NULL, dc);
    note("GDI fills and copies at %d bpp", bpp);
}

/* the chip's hardware cursor (or GDI's own, where there is none): GDI32's
 * arrow over a blue square for a few seconds, which scripts/cursorshot.py
 * looks at in a screenshot taken from outside (QEMU draws a chip's cursor
 * only into what it shows, not into the video memory) */
static void cursor(void)
{
    typedef void (WINAPI *CURSOR)(int, int, int);
    CURSOR cur = (CURSOR)(void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiCursor");
    CHECK(cur, "GDI32 has no W98RW_GdiCursor");
    HDC dc = GetDC(NULL);
    RECT r = { 300, 200, 364, 264 };
    HBRUSH b = CreateSolidBrush(RGB(0, 0, 255));
    FillRect(dc, &r, b);
    DeleteObject(b);
    GdiFlush();
    cur(310, 210, 1);
    note("cursor shown at 310,210");
    Sleep(3000);
    cur(310, 210, 0);
    COLORREF blue = GetNearestColor(dc, RGB(0, 0, 255));
    CHECK(GetPixel(dc, 310, 210) == blue && GetPixel(dc, 312, 213) == blue, "the screen under the cursor is %06x",
          (unsigned)GetPixel(dc, 312, 213));
    ReleaseDC(NULL, dc);
}

void __stdcall start(void)
{
    HMODULE g = LoadLibraryA("GDI32.DLL");
    W98RW_DISPACCEL get = g ? (W98RW_DISPACCEL)(void *)GetProcAddress(g, "W98RW_DispAccel") : NULL;
    acc = get ? get() : NULL;
    CHECK(acc && acc->size >= sizeof *acc, "no accelerator");
    if (acc->vendor == 0x1013)
        CHECK(GetModuleHandleA("RWCIRRUS.DLL") && !GetModuleHandleA("RWRADEON.DLL"), "Cirrus module");
    if (acc->vendor == 0x1002 && acc->device == 0x5159)
        CHECK(GetModuleHandleA("RWRADEON.DLL") && !GetModuleHandleA("RWMACH64.DLL"), "RV100 module");
    note("%s (%04x:%04x), %u KiB; fills %x, copies %x, keys %x", acc->name, acc->vendor, acc->device,
         (unsigned)(acc->vram_size >> 10), (unsigned)acc->fill_bpp, (unsigned)acc->copy_bpp,
         (unsigned)acc->srckey_bpp);
    /* in the upper half: past the desktop (640x480 at the start) */
    DWORD base = (acc->vram_size / 2) & ~0xFFFFu;
    CHECK(base >= 0x100000u, "%u KiB is too little", (unsigned)(acc->vram_size >> 10));
    card = acc->vram + base;
    for (int bypp = 1; bypp <= 4; bypp++)
        depth(base, bypp);
    gdi();
    cursor();
    note("PASS");
    ExitProcess(0);
}
