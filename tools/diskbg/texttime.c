/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long DrawText takes for what programs mostly ask of it: labels,
 * drawn and measured, wrapped and cut to "...", and a long text. In two
 * fonts, into the screen and into a bitmap. Run through scripts/wndgap.sh
 * with PROBE=TEXTTIME, on Windows 98 SE from StartUp. With PHASE each
 * operation is a phase of tools/qprof, counted from 1. */
#include <windows.h>

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

#define LONG_N 30000
static char *text, *tabbed, *amps;
static HDC dc;

static const char *const label[] = {
    "&Open", "Cancel", "File &name:", "Save as &type:", "Use &large icons", "OK",
    "Show the clock in the taskbar", "&Colours",
};
#define LABELS (sizeof label / sizeof label[0])
static const char wrapped[] = "This program cannot be started because one of the files it needs is missing or damaged. "
                              "Install the program again.";
static const char path[] = "C:\\Program Files\\Common Files\\System\\A long directory name\\document.txt";

static int labels(int n, UINT f)
{
    int h = 0;
    for (int i = 0; i < n; i++) {
        RECT r = { 8, 8 + i % 16 * 20, 208, 28 + i % 16 * 20 };
        h += DrawTextA(dc, label[(unsigned)i % LABELS], -1, &r, f);
    }
    return h > 0;
}
static int draw_left(void) { return labels(300, DT_SINGLELINE | DT_VCENTER); }
static int draw_centre(void) { return labels(300, DT_SINGLELINE | DT_VCENTER | DT_CENTER); }
static int draw_static(void) { return labels(300, DT_EXPANDTABS | DT_WORDBREAK); }
static int calc(void) { return labels(1000, DT_CALCRECT | DT_SINGLELINE); }

static int many(const char *s, int n, int width, UINT f)
{
    int h = 0;
    for (int i = 0; i < n; i++) {
        RECT r = { 8, 8, 8 + width, 108 };
        h += DrawTextA(dc, s, -1, &r, f);
    }
    return h > 0;
}
static int wrap_calc(void) { return many(wrapped, 200, 200, DT_CALCRECT | DT_WORDBREAK); }
static int wrap_draw(void) { return many(wrapped, 100, 200, DT_WORDBREAK); }
static int end_calc(void) { return many(wrapped, 200, 200, DT_CALCRECT | DT_SINGLELINE | DT_END_ELLIPSIS); }
static int end_draw(void) { return many(wrapped, 200, 200, DT_SINGLELINE | DT_END_ELLIPSIS); }
static int end_noprefix(void) { return many(wrapped, 200, 200, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); }
static int path_draw(void) { return many(path, 200, 200, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX); }

static int all(const char *s, int bottom, UINT f)
{
    RECT r = { 8, 8, 308, 8 + bottom };
    return DrawTextA(dc, s, -1, &r, f) > 0;
}
static int long_calc(void) { return all(text, 200, DT_CALCRECT | DT_WORDBREAK); }
static int long_amps(void) { return all(amps, 200, DT_CALCRECT | DT_WORDBREAK); }
static int long_tabs(void) { return all(tabbed, 200, DT_CALCRECT | DT_WORDBREAK | DT_EXPANDTABS); }
static int long_draw(void) { return all(text, 200, DT_WORDBREAK); }
static int long_end(void) { return all(text, 200, DT_WORDBREAK | DT_END_ELLIPSIS); }

static const struct op { const char *name; int (*fn)(void); } ops[] = {
    { "labels-300", draw_left }, { "centred-300", draw_centre }, { "statics-300", draw_static }, { "calc-1000", calc },
    { "wrap-calc-200", wrap_calc }, { "wrap-draw-100", wrap_draw },
    { "end-calc-200", end_calc }, { "end-draw-200", end_draw }, { "end-noprefix-200", end_noprefix },
    { "path-draw-200", path_draw },
    { "long-calc", long_calc }, { "long-amps", long_amps }, { "long-tabs", long_tabs },
    { "long-draw", long_draw }, { "long-end", long_end },
};
#define NOPS ((int)(sizeof ops / sizeof ops[0]))

/* tools/qprof's marker, MOV EAX, 4D5250xxh: written as code since it is an immediate */
static void phase(int n)
{
#ifdef PHASE
    static BYTE code[] = { 0xB8, 0, 0x50, 0x52, 0x4D, 0xC3 };
    static BYTE *at;
    if (!at) {
        at = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        for (int i = 0; i < 32; i++)
            for (int k = 0; k < 6; k++)
                at[i * 16 + k] = k == 1 ? (BYTE)i : code[k];
    }
    ((void (*)(void))(at + n * 16))();
#else
    (void)n;
#endif
}

static void run(const char *where, const char *font)
{
    LARGE_INTEGER a, b, f;
    char line[120];
    QueryPerformanceFrequency(&f);
    for (int i = 0; i < NOPS; i++) {
        int ok = ops[i].fn();                   /* once before: the glyphs are made */
        Sleep(20);
        QueryPerformanceCounter(&a);
        phase(i + 1);
        ok &= ops[i].fn();
        phase(0);
        QueryPerformanceCounter(&b);
        DWORD us = (DWORD)MulDiv((int)(b.QuadPart - a.QuadPart), 1000000, (int)f.QuadPart);
        wsprintfA(line, "TEXTTIME %s %s %s us=%lu%s\r\n", where, font, ops[i].name, us, ok ? "" : " FAIL");
        emit(line);
    }
}

void WINAPI start(void)
{
    text = VirtualAlloc(NULL, 3 * 65536, MEM_COMMIT, PAGE_READWRITE);
    tabbed = text + 65536;
    amps = tabbed + 65536;
    for (int i = 0; i < LONG_N; i++) {
        text[i] = i % 7 == 6 ? ' ' : (char)('a' + i % 26);
        tabbed[i] = i % 35 == 34 ? '\t' : text[i];
        amps[i] = i % 35 == 28 ? '&' : text[i];
    }
#ifndef PHASE
    Sleep(4000);                                /* the desktop is up */
#endif
    HWND h = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 400, 400, NULL, NULL, NULL, NULL);
    MSG m;
    UpdateWindow(h);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    HDC scr = GetDC(h), mem = CreateCompatibleDC(scr);
    HBITMAP bmp = CreateCompatibleBitmap(scr, 400, 400);
    SelectObject(mem, bmp);
    for (int k = 0; k < 4; k++) {
        TEXTMETRICA tm;
        char line[120];
        dc = k & 2 ? mem : scr;
        SelectObject(dc, GetStockObject(k & 1 ? DEFAULT_GUI_FONT : ANSI_FIXED_FONT));
        GetTextMetricsA(dc, &tm);
        wsprintfA(line, "TEXTTIME font height=%ld average=%ld type=%d bpp=%d\r\n", tm.tmHeight, tm.tmAveCharWidth,
                  tm.tmPitchAndFamily, GetDeviceCaps(dc, BITSPIXEL));
        emit(line);
        run(k & 2 ? "bitmap" : "screen", k & 1 ? "gui" : "fixed");
#ifdef PHASE
        if (k == 1)
            break;
#endif
    }
    emit("TEXTTIME done\r\n");
    ExitProcess(0);
}
