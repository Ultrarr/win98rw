/* W98BENCH.EXE and W98BNCHX.EXE - a benchmark to run on a real laptop:
 * once in its own Windows 95 or 98, once in win98rw (docs/BENCH.md, "On a
 * real laptop").
 *
 * Press Start and leave the machine alone. The numbers go to WIN95.TXT,
 * WIN98.TXT or WIN98RW.TXT next to the program (the next runs: WIN98-2.TXT
 * ...), each line on the disk before the next test starts. When the folder
 * has the other system's file too, COMPARE.TXT puts both side by side. At
 * the end the numbers fill the screen, to be photographed: a laptop may
 * have no drive or cable to take the files along.
 *   /A  start at once and exit at the end
 *   /Q  a small disk file (4 MB: for a check of the program itself)
 *
 * W98BENCH.EXE never touches DirectX. W98BNCHX.EXE (WITH_DIRECTX) is the
 * same with DirectDraw in full screen at the end, and its files are
 * WIN95X.TXT, WIN98X.TXT and WIN98RWX.TXT, so that each program compares
 * only with itself.
 *
 * It needs no TSC: the clock is QueryPerformanceCounter, and the CMOS
 * clock checks it over the whole run. A system that loses timer ticks
 * would otherwise look faster than it is. DirectDraw is loaded only when
 * it is there, all else is in the first Windows 95.
 *
 * A child mode, /C, exits at once and another, /W, opens a window first.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#ifdef WITH_DIRECTX
#include <ddraw.h>
#define NAME "W98BNCHX"
#define SUFFIX "X"
#define MODE_TEXT " and changes its mode;"
#else
#define NAME "W98BENCH"
#define SUFFIX ""
#define MODE_TEXT ";"
#endif
#include "../../tests/lib/guest.h"

typedef unsigned long long u64;

static HINSTANCE inst;
static HWND top, view, button, photo;
static HWND stage;                      /* the bare window tests draw in */
static HANDLE out = INVALID_HANDLE_VALUE;
static char dir[MAX_PATH], self[MAX_PATH], result_name[MAX_PATH];
static const char *system_name;
static char machine_line[60];           /* the processor and the screen */
static char screen_line[60];            /* as in the file */
static int auto_run, quick, running;
static u64 freq;

/* ---- text ---------------------------------------------------------------- */

static char shown[32000];

static void show(const char *s)
{
    int have = lstrlenA(shown), n = lstrlenA(s);
    if (have + n + 3 < (int)sizeof shown) {
        lstrcpyA(shown + have, s);
        lstrcatA(shown, "\r\n");
    }
    SetWindowTextA(view, shown);
    SendMessageA(view, EM_LINESCROLL, 0, 10000);
    UpdateWindow(top);
    pump();
}

static void put(HANDLE f, const char *s)
{
    DWORD n;
    if (f == INVALID_HANDLE_VALUE)
        return;
    WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
}

/* on the disk before the next test: that one may hang the machine */
static void line(const char *s)
{
    put(out, s);
    if (out != INVALID_HANDLE_VALUE)
        FlushFileBuffers(out);
    show(s);
}

static void in_dir(char *path, const char *name)
{
    wsprintfA(path, "%s%s", dir, name);
}

/* ---- results ------------------------------------------------------------- */

struct result {
    char id[16], unit[8];
    const char *what;
    DWORD v;                            /* hundredths of the unit */
    int more;                           /* more is better */
    int disk;                           /* depends on the drive in the laptop */
};
static struct result res[80];
static int nres, disk_part;

static void number(char *t, DWORD v)
{
    wsprintfA(t, "%lu.%02lu", v / 100, v % 100);
}

static void result(const char *id, const char *what, u64 v, const char *unit, int more)
{
    char t[16], l[200];
    struct result *r = &res[nres];
    if (nres == sizeof res / sizeof *res)
        return;
    nres++;
    lstrcpyA(r->id, id);
    lstrcpyA(r->unit, unit);
    r->what = what;
    r->v = v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (DWORD)v;
    r->more = more;
    r->disk = disk_part;
    number(t, r->v);
    wsprintfA(l, "%-10s %10s %-5s %s", id, t, unit, what);
    line(l);
}

static void failed(const char *id, const char *what)
{
    char l[200];
    wsprintfA(l, "%-10s %10s %-5s %s", id, "-", "", what);
    line(l);
}

static void section(const char *name)
{
    char l[100];
    line("");
    wsprintfA(l, "[%s]", name);
    line(l);
}

/* ---- time ---------------------------------------------------------------- */

static u64 now(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (u64)c.QuadPart;
}

static u64 ms_counts(DWORD ms) { return freq * ms / 1000; }

static u64 median(u64 a, u64 b, u64 c)
{
    if (a > b) { u64 t = a; a = b; b = t; }
    if (b > c) b = c;
    return a > b ? a : b;
}

/* What one call of f takes, in counts * 256 (0: f failed): so many calls
 * that they take a third of a second, the median of three such rounds. */
typedef int (*test_fn)(void);

static u64 round_of(test_fn f, DWORD n)
{
    u64 t0 = now();
    DWORD i;
    for (i = 0; i < n; i++)
        if (!f())
            return 0;
    GdiFlush();
    return now() - t0;
}

static u64 cost(test_fn f)
{
    DWORD n = 1;
    u64 t, a, b;
    pump();
    if (!f())                           /* fills the caches */
        return 0;
    for (;; n *= 2) {
        if (!(t = round_of(f, n)))
            return 0;
        if (t >= ms_counts(300) || n >= 1u << 22)
            break;
    }
    a = round_of(f, n);
    b = round_of(f, n);
    return a && b ? (median(t, a, b) << 8) / n : 0;
}

/* a time per call in microseconds or milliseconds */
static void time_us(const char *id, const char *what, test_fn f)
{
    u64 c = cost(f);
    if (c) result(id, what, (c * 100000000u / freq) >> 8, "us", 0);
    else failed(id, what);
}

static void time_ms(const char *id, const char *what, test_fn f)
{
    u64 c = cost(f);
    if (c) result(id, what, (c * 100000u / freq) >> 8, "ms", 0);
    else failed(id, what);
}

/* f moves kb kilobytes */
static void rate(const char *id, const char *what, test_fn f, DWORD kb)
{
    u64 c = cost(f);
    if (c) result(id, what, ((u64)kb * freq * 256 * 100 / 1024) / c, "MB/s", 1);
    else failed(id, what);
}

/* The CMOS clock, which runs without the system. Its ports answer a Win32
 * program on Windows 9x. */
static int cmos(int reg)
{
    unsigned char v;
    __asm__ volatile("outb %1, $0x70\n\tinb $0x71, %0" : "=a"(v) : "0"((unsigned char)reg));
    return v;
}

static int cmos_second_of_day(void)
{
    int s, m, h, i, binary;
    for (i = 0; i < 1000; i++) {
        s = cmos(0); m = cmos(2); h = cmos(4);
        binary = cmos(11) & 4;
        if (s == cmos(0) && m == cmos(2) && h == cmos(4))
            break;
    }
    if (i == 1000)
        return -1;
    if (!binary) {
        s = (s >> 4) * 10 + (s & 15);
        m = (m >> 4) * 10 + (m & 15);
        h = (h >> 4 & 7) * 10 + (h & 15);   /* 12-hour clocks: 12 h off at worst */
    }
    return s < 60 && m < 60 && h < 24 ? h * 3600 + m * 60 + s : -1;
}

/* waits for the next second: its number, and the counter then */
static int second_starts(u64 *at)
{
    int s = cmos_second_of_day(), n;
    u64 end = now() + 3 * freq;
    while ((n = cmos_second_of_day()) == s)
        if (now() > end)
            return -1;
    *at = now();
    return n;
}

/* ---- processor and memory ------------------------------------------------ */

static volatile DWORD sink;

static int cpu_int(void)
{
    DWORD i, x = 1, s = 0;
    for (i = 0; i < 100000; i++) {
        x = x * 1664525u + 1013904223u;
        s += (x >> 7) ^ i;
        if (x & 0x100) s ^= 0x5A5A5A5Au;
    }
    sink = s;
    return 1;
}

static int cpu_fpu(void)
{
    volatile double r;
    double x = 1.0, y = 0.5;
    int i;
    for (i = 0; i < 20000; i++) {
        x = x * 1.0000001 + y * 0.25;
        y = (y + 3.0) / (x + 1.0);
    }
    r = x + y;
    (void)r;
    return 1;
}

#define BLOCK (512 * 1024)
static char *mem_a, *mem_b;
static int mem_copy(void) { memcpy(mem_a, mem_b, BLOCK); return 1; }
static int mem_fill(void)
{
    void *d = mem_a;
    DWORD n = BLOCK / 4;
    __asm__ volatile("rep stosl" : "+D"(d), "+c"(n) : "a"(0x11223344) : "memory");
    return 1;
}
static int mem_read(void)
{
    DWORD *p = (DWORD *)mem_a, s = 0, i;
    for (i = 0; i < BLOCK / 4; i += 4)
        s += p[i] + p[i + 1] + p[i + 2] + p[i + 3];
    sink = s;
    return 1;
}

static void spin(DWORD n)
{
    __asm__ volatile("1: decl %0\n\tjnz 1b" : "+r"(n) :: "cc");
}

/* A loop in short pieces: one that nothing interrupted is the fastest, and
 * what the others take longer went to the system. */
static DWORD piece;                     /* iterations of about 0.4 ms */
static u64 piece_counts;                /* what the fastest one took */

static DWORD spin_pieces(DWORD ms, u64 *took)
{
    u64 t0 = now(), t = t0, end = t0 + ms_counts(ms), n;
    DWORD pieces = 0;
    do {
        spin(piece);
        n = now();
        if (n - t < piece_counts)
            piece_counts = n - t;
        t = n;
        pieces++;
    } while (t < end);
    *took = t - t0;
    return pieces;
}

static void system_share(void)
{
    u64 t, took;
    DWORD pieces;
    for (piece = 256;; piece *= 2) {
        t = now();
        spin(piece);
        t = now() - t;
        if (t >= freq / 4000)
            break;
    }
    piece_counts = ~(u64)0;
    pieces = spin_pieces(3000, &took);
    t = pieces * piece_counts;
    result("cpu.system", "processor time the resting system takes from a program",
           t < took ? (took - t) * 10000 / took : 0, "%", 0);
}

static void processor(void)
{
    section("Processor and memory");
    time_ms("cpu.int", "integer loop, 100,000 rounds", cpu_int);
    time_ms("cpu.fpu", "floating point loop, 20,000 rounds", cpu_fpu);
    mem_a = VirtualAlloc(NULL, 2 * BLOCK, MEM_COMMIT, PAGE_READWRITE);
    if (mem_a) {
        mem_b = mem_a + BLOCK;
        memset(mem_a, 1, 2 * BLOCK);
        rate("mem.copy", "copy 512 KB", mem_copy, BLOCK / 1024);
        rate("mem.fill", "fill 512 KB", mem_fill, BLOCK / 1024);
        rate("mem.read", "read 512 KB", mem_read, BLOCK / 1024);
        VirtualFree(mem_a, 0, MEM_RELEASE);
    }
    system_share();
}

/* ---- programs, threads, memory calls ------------------------------------- */

static int run_child(const char *arg)
{
    char l[MAX_PATH + 8];
    PROCESS_INFORMATION pi;
    int ok;
    wsprintfA(l, "\"%s\" %s", self, arg);
    if (!spawn(NULL, l, NULL, &pi))
        return 0;
    ok = WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0;
    if (!ok)
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    return ok;
}
static int start_plain(void) { return run_child("/C"); }
static int start_window(void) { return run_child("/W"); }

static DWORD WINAPI thread_ends(void *p) { return 0; }
static int thread_run(void)
{
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, thread_ends, NULL, 0, &id);
    if (!t)
        return 0;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    return 1;
}

static HANDLE ping, pong;
static volatile int stop_thread;
static DWORD WINAPI thread_answers(void *p)
{
    for (;;) {
        WaitForSingleObject(ping, INFINITE);
        if (stop_thread)
            return 0;
        SetEvent(pong);
    }
}
static int thread_switch(void)
{
    SetEvent(ping);
    return WaitForSingleObject(pong, 5000) == WAIT_OBJECT_0;
}

static int virtual_mb(void)
{
    DWORD i;
    char *p = VirtualAlloc(NULL, 1 << 20, MEM_COMMIT, PAGE_READWRITE);
    if (!p)
        return 0;
    for (i = 0; i < 1 << 20; i += 4096)
        p[i] = 1;
    return VirtualFree(p, 0, MEM_RELEASE);
}

static int heap_blocks(void)
{
    static void *p[100];
    HANDLE h = GetProcessHeap();
    int i;
    for (i = 0; i < 100; i++)
        if (!(p[i] = HeapAlloc(h, 0, 16 + i * 7 % 200)))
            return 0;
    for (i = 0; i < 100; i++)
        HeapFree(h, 0, p[i * 37 % 100]);
    return 1;
}

static int ask_clock(void) { now(); return 1; }
static int sleep_1(void) { Sleep(1); return 1; }

static void programs(void)
{
    DWORD id;
    HANDLE t;
    section("Programs and threads");
    time_ms("run.plain", "start a program that ends at once", start_plain);
    time_ms("run.window", "start a program that opens a window", start_window);
    time_us("thr.create", "create a thread and wait for its end", thread_run);
    ping = CreateEventA(NULL, FALSE, FALSE, NULL);
    pong = CreateEventA(NULL, FALSE, FALSE, NULL);
    stop_thread = 0;
    if ((t = CreateThread(NULL, 0, thread_answers, NULL, 0, &id))) {
        time_us("thr.switch", "wake another thread and wait for its answer", thread_switch);
        stop_thread = 1;
        SetEvent(ping);
        WaitForSingleObject(t, 5000);
        CloseHandle(t);
    }
    CloseHandle(ping);
    CloseHandle(pong);
    time_ms("mem.alloc", "allocate, touch and free 1 MB", virtual_mb);
    time_us("mem.heap", "100 small heap blocks, allocate and free", heap_blocks);
    time_us("clk.ask", "one QueryPerformanceCounter", ask_clock);
    time_ms("clk.sleep", "how long Sleep(1) lasts", sleep_1);
}

/* ---- windows and messages ------------------------------------------------ */

static LRESULT CALLBACK plain_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        GetClientRect(w, &r);
        DrawTextA(dc, NAME, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static HWND open_window(void)
{
    HWND w = CreateWindowExA(0, "W98BenchPlain", NAME, WS_OVERLAPPEDWINDOW,
                             40, 40, 320, 200, NULL, NULL, inst, NULL);
    if (w) {
        ShowWindow(w, SW_SHOWNORMAL);
        UpdateWindow(w);
    }
    return w;
}
static int window_once(void)
{
    HWND w = open_window();
    return w && DestroyWindow(w);
}

static int form_once(void)
{
    static const char *const cls[4] = { "BUTTON", "EDIT", "STATIC", "LISTBOX" };
    HWND w = CreateWindowExA(0, "W98BenchPlain", "Form", WS_OVERLAPPEDWINDOW,
                             20, 20, 420, 320, NULL, NULL, inst, NULL);
    int i;
    if (!w)
        return 0;
    for (i = 0; i < 24; i++)
        if (!CreateWindowExA(0, cls[i % 4], "Item", WS_CHILD | WS_VISIBLE | WS_BORDER,
                             8 + i % 4 * 100, 8 + i / 4 * 46, 92, 38, w, NULL, inst, NULL))
            return 0;
    ShowWindow(w, SW_SHOWNORMAL);
    RedrawWindow(w, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN);
    return DestroyWindow(w);
}

static HWND target, list;
static int post_once(void)
{
    MSG m;
    PostMessageA(target, WM_USER, 0, 0);
    if (GetMessageA(&m, target, WM_USER, WM_USER) <= 0)
        return 0;
    DispatchMessageA(&m);
    return 1;
}
static int send_shell(void) { SendMessageA(target, WM_NULL, 0, 0); return 1; }
static int list_once(void)
{
    char t[32];
    int i;
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < 100; i++) {
        wsprintfA(t, "Line %d of the list", i * 37 % 100);
        if (SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)t) < 0)
            return 0;
    }
    UpdateWindow(list);
    return 1;
}

static void windows(void)
{
    section("Windows and messages");
    time_ms("win.open", "open, paint and close a window", window_once);
    time_ms("win.form", "the same with 24 buttons, fields and lists", form_once);
    target = CreateWindowExA(0, "W98BenchPlain", "", WS_POPUP, 0, 0, 16, 16, NULL, NULL, inst, NULL);
    time_us("msg.post", "post a message and get it", post_once);
    DestroyWindow(target);
    if ((target = FindWindowA("Shell_TrayWnd", NULL)))
        time_us("msg.send", "send a message to the taskbar's program", send_shell);
    else
        failed("msg.send", "send a message to the taskbar's program");
    list = CreateWindowExA(0, "LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_SORT,
                           0, 0, 300, 300, stage, NULL, inst, NULL);
    ShowWindow(stage, SW_SHOW);
    UpdateWindow(stage);
    time_ms("win.list", "fill a sorted list with 100 lines", list_once);
    DestroyWindow(list);
}

/* ---- drawing ------------------------------------------------------------- */

static HDC dc, mem_dc;
static DWORD seed;
static HFONT font;
static HBRUSH brush[8];
static BYTE *dib_bits;
static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } dib;
static HICON icon;

static int rnd(int n)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) % (DWORD)n);
}

static int draw_fill(void)
{
    RECT r = { 100, 60, 500, 360 };
    FillRect(dc, &r, brush[rnd(8)]);
    return 1;
}
static int draw_small(void)
{
    int i;
    for (i = 0; i < 100; i++) {
        RECT r;
        r.left = rnd(600); r.top = rnd(440);
        r.right = r.left + 12; r.bottom = r.top + 12;
        FillRect(dc, &r, brush[i & 7]);
    }
    return 1;
}
static int draw_lines(void)
{
    int i;
    MoveToEx(dc, 0, 0, NULL);
    for (i = 0; i < 100; i++)
        LineTo(dc, rnd(640), rnd(480));
    return 1;
}
static int draw_text(void)
{
    static const char t[] = "The quick brown fox jumps over the lazy dog 0123456789 (times)";
    int i;
    for (i = 0; i < 20; i++)
        TextOutA(dc, 8, 8 + i * 20, t, sizeof t - 1);
    return 1;
}
static int draw_scroll(void)
{
    return BitBlt(dc, 0, 0, 640, 464, dc, 0, 16, SRCCOPY);
}
static int draw_bitmap(void)
{
    return BitBlt(dc, rnd(300), rnd(200), 320, 200, mem_dc, 0, 0, SRCCOPY);
}
static int draw_icons(void)
{
    int i;
    for (i = 0; i < 50; i++)
        DrawIcon(dc, i % 10 * 60, i / 10 * 60, icon);
    return 1;
}
static int draw_dib(void)
{
    dib_bits[rnd(64000)] ^= 1;
    return SetDIBitsToDevice(dc, 160, 100, 320, 200, 0, 0, 0, 200, dib_bits,
                             (BITMAPINFO *)&dib, DIB_RGB_COLORS) != 0;
}
static int draw_stretch(void)
{
    dib_bits[rnd(64000)] ^= 1;
    return StretchDIBits(dc, 0, 40, 640, 400, 0, 0, 320, 200, dib_bits,
                         (BITMAPINFO *)&dib, DIB_RGB_COLORS, SRCCOPY) != (int)GDI_ERROR;
}

static void drawing(void)
{
    HBITMAP bmp;
    HGDIOBJ old, old_font;
    int i;
    section("Drawing (GDI, on the screen)");
    ShowWindow(stage, SW_SHOW);
    UpdateWindow(stage);
    pump();
    dc = GetDC(stage);
    mem_dc = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, 320, 200);
    old = SelectObject(mem_dc, bmp);
    dib_bits = VirtualAlloc(NULL, 64000, MEM_COMMIT, PAGE_READWRITE);
    if (!dib_bits || !bmp) {
        failed("gdi", "no memory");
        return;
    }
    dib.h.biSize = sizeof dib.h;
    dib.h.biWidth = 320;
    dib.h.biHeight = 200;
    dib.h.biPlanes = 1;
    dib.h.biBitCount = 8;
    for (i = 0; i < 256; i++) {
        dib.c[i].rgbRed = (BYTE)i;
        dib.c[i].rgbGreen = (BYTE)(255 - i);
        dib.c[i].rgbBlue = (BYTE)(i * 3);
    }
    for (i = 0; i < 64000; i++)
        dib_bits[i] = (BYTE)(i % 320 + i / 320);
    SetDIBitsToDevice(mem_dc, 0, 0, 320, 200, 0, 0, 0, 200, dib_bits, (BITMAPINFO *)&dib, DIB_RGB_COLORS);
    for (i = 0; i < 8; i++)
        brush[i] = CreateSolidBrush(RGB(i & 1 ? 255 : 0, i & 2 ? 255 : 0, i & 4 ? 255 : 0));
    icon = LoadIconA(NULL, (LPCSTR)IDI_EXCLAMATION);
    seed = 1;

    time_us("gdi.fill", "fill 400x300", draw_fill);
    time_ms("gdi.small", "fill 100 squares of 12x12", draw_small);
    time_ms("gdi.lines", "100 lines across the window", draw_lines);
    old_font = SelectObject(dc, GetStockObject(ANSI_FIXED_FONT));
    time_ms("gdi.text", "20 lines of 62 letters, system bitmap font", draw_text);
    font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, OUT_TT_ONLY_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    SelectObject(dc, font);
    time_ms("gdi.arial", "20 lines of 62 letters, Arial (TrueType)", draw_text);
    SelectObject(dc, old_font);
    DeleteObject(font);
    time_us("gdi.scroll", "scroll 640x464 by 16 lines", draw_scroll);
    time_ms("gdi.bitmap", "bitmap 320x200 to the screen", draw_bitmap);
    time_ms("gdi.icons", "50 icons", draw_icons);
    time_ms("gdi.dib", "picture in memory (8-bit DIB) 320x200", draw_dib);
    time_ms("gdi.zoom", "the same picture stretched to 640x400", draw_stretch);

    for (i = 0; i < 8; i++)
        DeleteObject(brush[i]);
    SelectObject(mem_dc, old);
    DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(stage, dc);
    VirtualFree(dib_bits, 0, MEM_RELEASE);
}

/* ---- DirectDraw, full screen --------------------------------------------- */

#ifdef WITH_DIRECTX

static IDirectDraw *dd;
static IDirectDrawSurface *front, *back, *sys;
static BYTE *picture;

static int dd_fill(void)
{
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = (DWORD)rnd(256);
    return !IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}
static int dd_blt(void)
{
    return !IDirectDrawSurface_Blt(back, NULL, sys, NULL, DDBLT_WAIT, NULL);
}
/* as a game that draws itself: the frame in memory, then row by row */
static int dd_copy(void)
{
    DDSURFACEDESC d;
    int y;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (IDirectDrawSurface_Lock(back, NULL, &d, DDLOCK_WAIT, NULL))
        return 0;
    for (y = 0; y < 480; y++)
        memcpy((BYTE *)d.lpSurface + y * d.lPitch, picture + y * 640, 640);
    return !IDirectDrawSurface_Unlock(back, NULL);
}
static int dd_flip(void)
{
    return dd_copy() && !IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
}

static void directdraw(void)
{
    static const char *const ids[4] = { "dd.fill", "dd.blt", "dd.copy", "dd.flip" };
    static const char *const whats[4] = {
        "fill the back buffer", "Blt from system memory to the back buffer",
        "Lock and copy a frame to the back buffer", "the same and Flip (waits for the display)" };
    static const test_fn fns[4] = { dd_fill, dd_blt, dd_copy, dd_flip };
    __typeof__(&DirectDrawCreate) create;
    DDSURFACEDESC d;
    DDSCAPS caps;
    struct { int ok; u64 c; } got[4];
    int i, ready = 0;
    HRESULT hr = -1;

    section("DirectDraw, full screen 640x480, 256 colours");
    create = DLLFN("DDRAW.DLL", DirectDrawCreate);
    if (!create || create(NULL, &dd, NULL)) {
        line("no DirectDraw on this system");
        return;
    }
    line("The screen changes its mode now...");
    ShowWindow(stage, SW_SHOW);
    if (!(hr = IDirectDraw_SetCooperativeLevel(dd, stage, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) &&
        !(hr = IDirectDraw_SetDisplayMode(dd, 640, 480, 8))) {
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
        d.dwBackBufferCount = 1;
        hr = IDirectDraw_CreateSurface(dd, &d, &front, NULL);
        if (!hr) {
            caps.dwCaps = DDSCAPS_BACKBUFFER;
            hr = IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
        }
        if (!hr) {
            memset(&d, 0, sizeof d);
            d.dwSize = sizeof d;
            d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
            d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
            d.dwWidth = 640;
            d.dwHeight = 480;
            hr = IDirectDraw_CreateSurface(dd, &d, &sys, NULL);
        }
        picture = VirtualAlloc(NULL, 640 * 480, MEM_COMMIT, PAGE_READWRITE);
        ready = !hr && picture;
    }
    memset(got, 0, sizeof got);
    if (ready) {
        for (i = 0; i < 640 * 480; i++)
            picture[i] = (BYTE)(i % 640 + i / 640);
        for (i = 0; i < 4; i++)
            got[i].c = cost(fns[i]);
    }
    if (sys) IDirectDrawSurface_Release(sys);
    if (front) IDirectDrawSurface_Release(front);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    IDirectDraw_Release(dd);
    if (picture) VirtualFree(picture, 0, MEM_RELEASE);
    ShowWindow(stage, SW_HIDE);
    pump();
    if (!ready) {
        char l[80];
        wsprintfA(l, "not possible here (%08lx)", hr);
        line(l);
        return;
    }
    for (i = 0; i < 4; i++)
        if (got[i].c) result(ids[i], whats[i], freq * 256 * 100 / got[i].c, "fps", 1);
        else failed(ids[i], whats[i]);
}

#endif /* WITH_DIRECTX */

/* ---- files --------------------------------------------------------------- */

#define CHUNK 32768
static char *io;
static char work[MAX_PATH];             /* the folder of the test files, with \ */

static void in_work(char *path, const char *name) { wsprintfA(path, "%s%s", work, name); }

static HANDLE file(const char *name, int write)
{
    char p[MAX_PATH];
    in_work(p, name);
    return write ? CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)
                 : CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static int make_small(const char *name, DWORD size)
{
    DWORD n;
    HANDLE f = file(name, 1);
    int ok;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ok = WriteFile(f, io, size, &n, NULL) && n == size;
    return CloseHandle(f) && ok;
}

static int file_open(void)
{
    HANDLE f = file("FILE07.TMP", 0);
    return f != INVALID_HANDLE_VALUE && CloseHandle(f);
}
static int file_list(void)
{
    char p[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int n = 0;
    in_work(p, "*.*");
    if ((h = FindFirstFileA(p, &fd)) == INVALID_HANDLE_VALUE)
        return 0;
    do n++; while (FindNextFileA(h, &fd));
    FindClose(h);
    return n >= 30;
}
static int file_again(void)             /* 256 KB that are in the disk cache */
{
    DWORD n, i;
    HANDLE f = file("CACHED.TMP", 0);
    int ok = f != INVALID_HANDLE_VALUE;
    for (i = 0; ok && i < 256 / 4; i++)
        ok = ReadFile(f, io, 4096, &n, NULL) && n == 4096;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok;
}

static DWORD big_mb;

static volatile DWORD read_kb;
static volatile int stop_reading;
static DWORD WINAPI reader(void *p)
{
    char *buf = VirtualAlloc(NULL, CHUNK, MEM_COMMIT, PAGE_READWRITE);
    HANDLE f = file("BIG.TMP", 0);
    DWORD n;
    while (buf && !stop_reading && ReadFile(f, buf, CHUNK, &n, NULL)) {
        if (!n) SetFilePointer(f, 0, NULL, FILE_BEGIN);
        read_kb += n / 1024;
    }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    CloseHandle(f);
    return 0;
}

static u64 kb_per_s(DWORD kb, u64 counts) { return counts ? (u64)kb * freq * 100 / counts : 0; }

/* the big file from its start to its end; 0: failed */
static u64 big_write(void)
{
    DWORD i, n;
    u64 t0 = now();
    HANDLE f = file("BIG.TMP", 1);
    int ok = f != INVALID_HANDLE_VALUE;
    for (i = 0; ok && i < big_mb * 1024 * 1024 / CHUNK; i++) {
        *(DWORD *)io = i;
        ok = WriteFile(f, io, CHUNK, &n, NULL) && n == CHUNK;
    }
    ok = ok && FlushFileBuffers(f);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok ? now() - t0 : 0;
}
static u64 big_read(void)
{
    DWORD i, n;
    u64 t0 = now();
    HANDLE f = file("BIG.TMP", 0);
    int ok = f != INVALID_HANDLE_VALUE;
    for (i = 0; ok && i < big_mb * 1024 * 1024 / CHUNK; i++)
        ok = ReadFile(f, io, CHUNK, &n, NULL) && n == CHUNK && *(DWORD *)io == i;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok ? now() - t0 : 0;
}

static void files(void)
{
    char name[16], l[120], root[4];
    DWORD spc = 0, bps = 0, free = 0, total = 0, i, n, id, pieces;
    MEMORYSTATUS ms;
    HANDLE f, t;
    u64 t0, took;
    int ok;

    section("Files in the disk cache (the system, not the drive)");
    in_dir(work, "BENCHTMP");
    ok = CreateDirectoryA(work, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    lstrcatA(work, "\\");
    io = VirtualAlloc(NULL, CHUNK, MEM_COMMIT, PAGE_READWRITE);
    if (!io || !ok) {
        failed("file", "cannot make the folder BENCHTMP");
        return;
    }
    memset(io, 0x5A, CHUNK);
    for (i = 0; i < 30 && ok; i++) {
        wsprintfA(name, "FILE%02lu.TMP", i);
        ok = make_small(name, 1024);
    }
    f = file("CACHED.TMP", 1);
    for (i = 0; i < 8; i++)
        ok = WriteFile(f, io, CHUNK, &n, NULL) && n == CHUNK && ok;
    FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok)
        line("The disk is full or cannot be written.");
    time_us("file.open", "open and close a file", file_open);
    time_ms("file.list", "list a folder of 31 files", file_list);
    rate("file.again", "read 256 KB again in 4 KB calls", file_again, 256);

    disk_part = 1;
    section("Drive (compare only when both systems ran from the same one)");
    wsprintfA(root, "%.3s", dir);
    GetDiskFreeSpaceA(root, &spc, &bps, &free, &total);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    /* more than all the memory, so that the cache cannot hold it */
    big_mb = quick ? 4 : ((ms.dwTotalPhys >> 20) + 4) / 4 * 4 + 4;
    if (big_mb > 40)
        big_mb = 40;
    i = (DWORD)((u64)free * spc * bps >> 20);
    if (big_mb + 2 > i) {
        big_mb = i > 6 ? (i - 2) & ~3u : 0;
        line("Little room on the disk: a smaller file, its numbers do not compare.");
    }
    if (!big_mb) {
        failed("disk", "no room");
    } else {
        wsprintfA(l, "File of %lu MB; this takes minutes on a slow drive...", big_mb);
        line(l);
        if ((took = big_write()))
            result("disk.write", "write the file, to the drive", kb_per_s(big_mb << 10, took), "KB/s", 1);
        else
            failed("disk.write", "write the file, to the drive");
        if (took && (took = big_read()))
            result("disk.read", "read it from start to end", kb_per_s(big_mb << 10, took), "KB/s", 1);
        else
            failed("disk.read", "read it from start to end");
        f = took ? file("BIG.TMP", 0) : INVALID_HANDLE_VALUE;
        if (f != INVALID_HANDLE_VALUE) {
            seed = 7;
            t0 = now();
            for (i = 0, ok = 1; i < 200 && ok; i++) {
                SetFilePointer(f, rnd((int)(big_mb * 256)) * 4096, NULL, FILE_BEGIN);
                ok = ReadFile(f, io, 4096, &n, NULL) && n == 4096;
            }
            took = now() - t0;
            CloseHandle(f);
            if (ok)
                result("disk.seek", "read 4 KB somewhere in it", took * 100000 / freq / 200, "ms", 0);
            read_kb = 0;
            stop_reading = 0;
            if ((t = CreateThread(NULL, 0, reader, NULL, 0, &id))) {
                pieces = spin_pieces(6000, &took);
                n = read_kb;
                stop_reading = 1;
                WaitForSingleObject(t, 30000);
                CloseHandle(t);
                t0 = pieces * piece_counts;
                result("disk.left", "processor left to a program while another reads",
                       t0 < took ? t0 * 10000 / took : 10000, "%", 1);
                result("disk.with", "what that other one reads meanwhile", kb_per_s(n, took), "KB/s", 1);
            }
        }
    }
    t0 = now();
    for (i = 0, ok = 1; i < 50 && ok; i++) {
        wsprintfA(name, "NEW%02lu.TMP", i);
        ok = make_small(name, 2048);
    }
    for (i = 0; i < 50; i++) {
        char p[MAX_PATH];
        wsprintfA(name, "NEW%02lu.TMP", i);
        in_work(p, name);
        ok = DeleteFileA(p) && ok;
    }
    took = now() - t0;
    if (ok)
        result("disk.small", "create and delete a file of 2 KB", took * 100000 / freq / 50, "ms", 0);
    else
        failed("disk.small", "create and delete a file of 2 KB");
    disk_part = 0;
}

/* only what this program made */
static void clean_up(void)
{
    char p[MAX_PATH], name[16];
    int i;
    if (!work[0])
        return;
    for (i = 0; i < 30; i++) {
        wsprintfA(name, "FILE%02d.TMP", i);
        in_work(p, name);
        DeleteFileA(p);
    }
    in_work(p, "CACHED.TMP");
    DeleteFileA(p);
    in_work(p, "BIG.TMP");
    DeleteFileA(p);
    p[lstrlenA(work) - 1] = 0;
    RemoveDirectoryA(p);
}

/* ---- the machine --------------------------------------------------------- */

static void cpu_name(char *t)
{
    DWORD f0, f1, a, b, c, d;
    char v[13];
    __asm__ volatile("pushfl; popl %0; movl %0, %1; xorl $0x200000, %0; pushl %0; popfl;"
                     "pushfl; popl %0; pushl %1; popfl" : "=&r"(f0), "=&r"(f1));
    if (!((f0 ^ f1) & 0x200000)) {
        lstrcpyA(t, "486 or older, without CPUID");
        return;
    }
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    ((DWORD *)v)[0] = b; ((DWORD *)v)[1] = d; ((DWORD *)v)[2] = c;
    v[12] = 0;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    wsprintfA(t, "%s family %lu model %lu", v, a >> 8 & 15, a >> 4 & 15);
}

static int is_win98rw(void)
{
    return GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_ProcessId") != NULL;
}

static void machine(void)
{
    char l[300], c[64], root[4];
    OSVERSIONINFOA v;
    SYSTEMTIME st;
    DWORD spc = 0, bps = 0, free = 0, total = 0;
    HDC s = GetDC(NULL);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    GetLocalTime(&st);
    wsprintfA(l, NAME " 1   %s   %04d-%02d-%02d %02d:%02d", system_name,
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    line(l);
    wsprintfA(l, "System      %s (reports %lu.%lu build %lu %s)", system_name, v.dwMajorVersion,
              v.dwMinorVersion, v.dwBuildNumber & 0xFFFF, v.szCSDVersion);
    line(l);
    cpu_name(c);
    wsprintfA(l, "Processor   %s", c);
    line(l);
    wsprintfA(machine_line, "%.34s  %dx%dx%d", c, GetDeviceCaps(s, HORZRES), GetDeviceCaps(s, VERTRES),
              GetDeviceCaps(s, BITSPIXEL) * GetDeviceCaps(s, PLANES));
    wsprintfA(l, "Screen      %dx%d, %d bits", GetDeviceCaps(s, HORZRES), GetDeviceCaps(s, VERTRES),
              GetDeviceCaps(s, BITSPIXEL) * GetDeviceCaps(s, PLANES));
    line(l);
    lstrcpynA(screen_line, l, sizeof screen_line);
    ReleaseDC(NULL, s);
    wsprintfA(root, "%.3s", dir);
    GetDiskFreeSpaceA(root, &spc, &bps, &free, &total);
    wsprintfA(l, "Drive       %s %lu MB, %lu MB free, clusters of %lu bytes", root,
              (DWORD)((u64)total * spc * bps >> 20), (DWORD)((u64)free * spc * bps >> 20), spc * bps);
    line(l);
}

static void memory(void)
{
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    section("Memory (before the tests, with this program open)");
    result("mem.total", "memory the system has", (u64)(ms.dwTotalPhys >> 10) * 100, "KB", 1);
    result("mem.used", "memory in use, the disk cache included",
           (u64)((ms.dwTotalPhys - ms.dwAvailPhys) >> 10) * 100, "KB", 0);
}

/* ---- comparison ---------------------------------------------------------- */

static int same_word(const char *l, const char *id)
{
    while (*id && *l == *id) l++, id++;
    return !*id && (*l == ' ');
}

static int has_line(const char *t, const char *l)
{
    int i;
    for (; *t; t++) {
        for (i = 0; l[i] && t[i] == l[i]; i++) {}
        if (!l[i] && t[i] == '\r')
            return 1;
        while (*t && *t != '\n') t++;
        if (!*t)
            break;
    }
    return 0;
}

/* the value of id in the text of a result file */
static int find_value(const char *t, const char *id, DWORD *v)
{
    for (; *t; t++) {
        if (same_word(t, id)) {
            DWORD n = 0;
            t += lstrlenA(id);
            while (*t == ' ') t++;
            if (*t < '0' || *t > '9')
                return 0;
            for (; (*t >= '0' && *t <= '9') || *t == '.'; t++)
                if (*t != '.') n = n * 10 + (DWORD)(*t - '0');
            *v = n;
            return 1;
        }
        while (*t && *t != '\n') t++;
        if (!*t)
            break;
    }
    return 0;
}

static void result_file(char *path, const char *sys_name, int n)
{
    char name[32];
    wsprintfA(name, n > 1 ? "%s" SUFFIX "-%d.TXT" : "%s" SUFFIX ".TXT", sys_name, n);
    in_dir(path, name);
}

static int exists(const char *path) { return GetFileAttributesA(path) != 0xFFFFFFFF; }

/* The pages for a photograph: the laptop may have no other way out for the
 * numbers. Each fills 640x480 and stays until a key or a click. */
#define PAGE_ROWS 29
static char page[6][PAGE_ROWS][80];
static int page_rows[6], pages, page_now = -1;

static void page_add(const char *l)
{
    if (!pages || page_rows[pages - 1] == PAGE_ROWS) {
        if (pages == 6)
            return;
        page_rows[pages++] = 0;
    }
    lstrcpynA(page[pages - 1][page_rows[pages - 1]++], l, 80);
}

static void page_paint(HDC d)
{
    RECT r = { 0, 0, 640, 480 };
    char t[80];
    int i;
    FillRect(d, &r, GetStockObject(WHITE_BRUSH));
    SelectObject(d, GetStockObject(ANSI_FIXED_FONT));
    SetTextColor(d, RGB(0, 0, 0));
    SetBkMode(d, TRANSPARENT);
    for (i = 0; i < page_rows[page_now]; i++)
        TextOutA(d, 6, 4 + i * 15, page[page_now][i], lstrlenA(page[page_now][i]));
    wsprintfA(t, "Page %d of %d - take a photo, then press a key or click", page_now + 1, pages);
    TextOutA(d, 6, 462, t, lstrlenA(t));
}

static LRESULT CALLBACK page_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (m) {
    case WM_PAINT:
        BeginPaint(w, &ps);
        page_paint(ps.hdc);
        EndPaint(w, &ps);
        return 0;
    case WM_KEYDOWN:
    case WM_LBUTTONDOWN:
        if (++page_now < pages)
            InvalidateRect(w, NULL, FALSE);
        else
            DestroyWindow(w);
        return 0;
    case WM_SETCURSOR:                  /* no pointer in the photo */
        SetCursor(NULL);
        return TRUE;
    case WM_DESTROY:
        page_now = -1;
        SetFocus(view);                 /* not on Start: one more key must not start a run */
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void pages_open(void)
{
    HWND w;
    if (!pages || page_now >= 0)
        return;
    page_now = 0;
    w = CreateWindowExA(WS_EX_TOPMOST, "W98BenchPage", NAME, WS_POPUP | WS_VISIBLE,
                        0, 0, 640, 480, top, NULL, inst, NULL);
    if (w) {
        SetForegroundWindow(w);
        SetFocus(w);
    } else
        page_now = -1;
}

/* all results on the first page, in two columns */
static void page_results(void)
{
    char l[120], c[60], t[16];
    int i, k, half = (nres + 1) / 2;
    pages = 0;
    wsprintfA(l, NAME " 1  %s  %s", system_name, machine_line);
    page_add(l);
    page_add("");
    for (i = 0; i < half; i++) {
        l[0] = 0;
        for (k = i; k < nres; k += half) {
            number(t, res[k].v);
            wsprintfA(c, "%-10s %10s %-5s     ", res[k].id, t, res[k].unit);
            lstrcatA(l, c);
        }
        page_add(l);
    }
    page_rows[0] = PAGE_ROWS;           /* a comparison starts on the next one */
}

static void compare_part(HANDLE f, const char *other, const char *other_name, int disk)
{
    char l[240], a[16], b[16], r[24];
    int i;
    for (i = 0; i < nres; i++) {
        struct result *q = &res[i];
        DWORD o;
        u64 hi, lo, x;
        const char *who;
        if (q->disk != disk || !find_value(other, q->id, &o))
            continue;
        number(a, o);
        number(b, q->v);
        /* how many times better, and which system; a percentage and the
         * whole memory have no such factor */
        r[0] = 0;
        who = "";
        if (o && q->v && q->unit[0] != '%' && lstrcmpA(q->id, "mem.total")) {
            hi = o > q->v ? o : q->v;
            lo = o > q->v ? q->v : o;
            x = (hi * 100 + lo / 2) / lo;
            if (x < 105)
                who = "same";
            else {
                who = (q->v > o) == (q->more != 0) ? system_name : other_name;
                wsprintfA(r, "x%lu.%02lu", (DWORD)(x / 100), (DWORD)(x % 100));
            }
        }
        wsprintfA(l, "%-10s %10s %10s %-5s %-8s%-8s %s", q->id, a, b, q->unit, who, r, q->what);
        put(f, l);
        show(l);
        wsprintfA(l, "%-10s %10s %10s %-5s %-8s%s", q->id, a, b, q->unit, who, r);
        page_add(l);
    }
}

static void compare(void)
{
    static const char *const names[3] = { "WIN95", "WIN98", "WIN98RW" };
    static char text[32000];
    char p[MAX_PATH], l[MAX_PATH + 80];
    int i, n;
    HANDLE f, g;
    DWORD got;
    for (i = 0; i < 3; i++) {
        /* two Windows are not compared: only win98rw with the other one */
        if (!lstrcmpA(names[i], system_name) || (i < 2 && lstrcmpA(system_name, "WIN98RW")))
            continue;
        for (n = 9; n > 0; n--) {
            result_file(p, names[i], n);
            if (exists(p))
                break;
        }
        if (!n || (f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)) == INVALID_HANDLE_VALUE)
            continue;
        got = 0;
        ReadFile(f, text, sizeof text - 1, &got, NULL);
        text[got] = 0;
        CloseHandle(f);
        in_dir(l, "COMPARE" SUFFIX ".TXT");
        g = CreateFileA(l, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        show("");
        wsprintfA(l, "%s against %s", base_name(p), base_name(result_name));
        put(g, l); show(l); page_add(l);
        wsprintfA(l, "%-10s %10s %10s %-5s %-14s", "", names[i], system_name, "", "better");
        put(g, l); show(l); page_add(l);
        if (!has_line(text, screen_line)) {
            lstrcpyA(l, "The screens had other modes: the gdi lines do not compare.");
            put(g, l); show(l); page_add(l);
        }
        compare_part(g, text, names[i], 0);
        lstrcpyA(l, "The drive (compare only when both ran from the same one):");
        put(g, l); show(l); page_add(l);
        compare_part(g, text, names[i], 1);
        if (g != INVALID_HANDLE_VALUE)
            CloseHandle(g);
        return;
    }
}

/* ---- the run ------------------------------------------------------------- */

static int open_results(void)
{
    int n;
    for (n = 1; n < 10; n++) {
        result_file(result_name, system_name, n);
        if (!exists(result_name) || n == 9)
            break;
    }
    out = CreateFileA(result_name, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    return out != INVALID_HANDLE_VALUE;
}

static void run(void)
{
    char l[MAX_PATH + 80];
    u64 c0, c1, real;
    DWORD tick0, tick1;
    int s0, s1;

    if (!open_results()) {
        MessageBoxA(top, "Cannot write the results next to the program.\n"
                         "Copy " NAME ".EXE to a folder on the hard disk and start it there.",
                    NAME, MB_ICONEXCLAMATION);
        return;
    }
    running = 1;
    EnableWindow(button, FALSE);
    EnableWindow(photo, FALSE);
    shown[0] = 0;
    nres = 0;
    SetWindowTextA(top, NAME " - running, please do not touch the laptop");
    machine();
    memory();
    s0 = second_starts(&c0);
    tick0 = GetTickCount();
    processor();
    programs();
    windows();
    drawing();
    ShowWindow(stage, SW_HIDE);
    files();
    clean_up();
#ifdef WITH_DIRECTX
    directdraw();
#endif
    s1 = second_starts(&c1);
    tick1 = GetTickCount();
    section("Clock (100 % is right; far from it, the times above are wrong)");
    if (s0 >= 0 && s1 >= 0) {
        real = (u64)((s1 - s0 + 86400) % 86400);
        if (real) {
            result("clk.count", "QueryPerformanceCounter against the CMOS clock",
                   (c1 - c0) * 10000 / freq / real, "%", 1);
            result("clk.tick", "GetTickCount against the CMOS clock",
                   (u64)(tick1 - tick0) * 10 / real, "%", 1);
        }
    } else
        failed("clk.count", "the CMOS clock does not answer");
    line("");
    line("done");
    CloseHandle(out);
    out = INVALID_HANDLE_VALUE;
    page_results();
    compare();
    show("");
    wsprintfA(l, "Finished. Results: %s", result_name);
    show(l);
    SetWindowTextA(top, NAME " - finished");
    EnableWindow(button, TRUE);
    EnableWindow(photo, TRUE);
    running = 0;
    SetFocus(view);
    if (!auto_run)
        pages_open();
}

static LRESULT CALLBACK top_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if ((HWND)lp == button && !running)
            PostMessageA(w, WM_APP, 0, 0);
        if ((HWND)lp == photo && !running)
            pages_open();
        return 0;
    case WM_SIZE:
        MoveWindow(button, 4, 4, 100, 24, TRUE);
        MoveWindow(photo, 110, 4, 140, 24, TRUE);
        MoveWindow(view, 0, 32, LOWORD(lp), HIWORD(lp) - 32, TRUE);
        return 0;
    case WM_CLOSE:
        if (!running)
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void window_class(const char *name, WNDPROC proc, HBRUSH back_brush)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    wc.hbrBackground = back_brush;
    wc.lpszClassName = name;
    RegisterClassA(&wc);
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    LARGE_INTEGER q;
    RECT area;
    MSG m;

    inst = GetModuleHandleA(NULL);
    if (*cmd == '"') {                  /* the folder's name may have a / or a - */
        for (cmd++; *cmd && *cmd != '"'; cmd++) {}
    } else
        while (*cmd && *cmd != ' ') cmd++;
    if (has(cmd, 'c'))
        ExitProcess(0);
    window_class("W98BenchPlain", plain_proc, (HBRUSH)(COLOR_WINDOW + 1));
    if (has(cmd, 'w')) {
        window_once();
        ExitProcess(0);
    }
    auto_run = has(cmd, 'a');
    quick = has(cmd, 'q');

    GetModuleFileNameA(NULL, self, sizeof self);
    lstrcpyA(dir, self);
    dir[base_name(self) - self] = 0;
    if (GetVersion() < 0x80000000u) {
        MessageBoxA(NULL, "This program is for Windows 95, Windows 98 and win98rw.", NAME, MB_OK);
        ExitProcess(1);
    }
    system_name = is_win98rw() ? "WIN98RW" : HIBYTE(LOWORD(GetVersion())) < 10 ? "WIN95" : "WIN98";
    if (!QueryPerformanceFrequency(&q) || !q.QuadPart) {
        MessageBoxA(NULL, "This system has no performance counter.", NAME, MB_OK);
        ExitProcess(1);
    }
    freq = (u64)q.QuadPart;

    window_class("W98BenchPage", page_proc, NULL);
    window_class("W98Bench", top_proc, (HBRUSH)(COLOR_BTNFACE + 1));
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &area, 0);
    top = CreateWindowExA(0, "W98Bench", NAME, WS_OVERLAPPEDWINDOW, area.left, area.top,
                          min(area.right - area.left, 660), min(area.bottom - area.top, 500),
                          NULL, NULL, inst, NULL);
    button = CreateWindowExA(0, "BUTTON", "Start", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                             0, 0, 10, 10, top, (HMENU)1, inst, NULL);
    photo = CreateWindowExA(0, "BUTTON", "Pages for a photo", WS_CHILD | WS_VISIBLE | WS_DISABLED,
                            0, 0, 10, 10, top, (HMENU)3, inst, NULL);
    view = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                           WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                           ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                           0, 0, 10, 10, top, (HMENU)2, inst, NULL);
    SendMessageA(view, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), FALSE);
    /* nothing may cover what the tests draw in */
    stage = CreateWindowExA(WS_EX_TOPMOST, "W98BenchPlain", "", WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, 640, 480, top, NULL, inst, NULL);
    SetWindowTextA(view, "Connect the power supply, close other programs, press Start.\r\n"
                         "It takes about 2 to 8 minutes. The screen flickers" MODE_TEXT "\r\n"
                         "please do not touch the keyboard or the mouse until it says Finished.\r\n");
    ShowWindow(top, SW_SHOWNORMAL);
    UpdateWindow(top);
    SetFocus(button);
    if (auto_run) {
        run();
        ExitProcess(0);
    }
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_APP && m.hwnd == top) {
            run();
            continue;
        }
        if (!IsDialogMessageA(top, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    ExitProcess(0);
}
