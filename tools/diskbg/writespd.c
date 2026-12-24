/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long a program waits when it writes files, and what the writing costs
 * the work it does next. The same program runs on Windows 98 SE
 * (docs/testing/win32.md, "Writing files"). Files go to C:\WS*.DAT, results to
 * port E9h and C:\WRITESPD.LOG. "WRITESPD verify" reads the files after a
 * restart, "WRITESPD quick" leaves out the slower half. "WRITESPD memory" only
 * writes 5 MB and at once uses a quarter, a half and five eighths of the
 * machine's memory ("verify memory" reads its file); "WRITESPD memory10" only
 * ten sixteenths, "memory10+" next to a busy thread. "WRITESPD tight" fills
 * ten sixteenths of the memory and keeps it, writes 5 MB, and draws into a
 * bitmap that is not in memory any more, alone and next to a busy thread. */
#include <windows.h>

#define PICTURE 288000              /* 400x240 pixels of 24 bits */
#define PICTURES 18
#define BIG (5 * 1024 * 1024)

static BYTE data[1024 * 1024 + 4096], back[65536];
static char text[8192];
static DWORD used, loops_ms;

void *memset(void *p, int c, size_t n)
{
    void *d = p;
    __asm__ volatile ("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return p;
}

static void emit(const char *p)
{
    for (; *p; ++p) {
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
        if (used < sizeof text - 1)
            text[used++] = *p;
    }
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[160];
        wsprintfA(line, "WRITESPD FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static __attribute__((noinline)) void spin(DWORD n)
{
    __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(n) :: "cc");
}

/* as much work as takes ms on an idle machine */
static void work(DWORD ms)
{
    while (ms--)
        spin(loops_ms);
}

/* the best of five: something may still run in the background */
static void calibrate(void)
{
    DWORD best = ~0u, n = 200000;
    for (DWORD i = 0; i < 5; i++) {
        DWORD t = GetTickCount(), now;
        while ((now = GetTickCount()) == t)
            ;
        spin(n * 40);               /* a second or so on a 486 */
        t = GetTickCount() - now;
        if (t < best)
            best = t;
    }
    loops_ms = n * 40 / best;
}

static BYTE at(DWORD seed, DWORD i) { return (BYTE)(i * 7 + (i >> 8) + (i >> 16) * 3 + seed); }

static HANDLE file(const char *name, DWORD how)
{
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    check(h != INVALID_HANDLE_VALUE, name);
    return h;
}

/* Each part of a file is the start of data: the seed tells them apart. */
static void fill(DWORD seed)
{
    for (DWORD i = 0; i < sizeof data; i++)
        data[i] = at(seed, i);
}

/* total bytes in calls of part, pause ms of work after each: the time of all, in
 * WriteFile and of the longest call, then of 2 s of work, and of a flush */
static void series(const char *label, const char *name, DWORD how, DWORD total, DWORD part, DWORD pause, DWORD after)
{
    char line[200];
    DWORD n, in = 0, peak = 0, t0 = GetTickCount();
    HANDLE h = file(name, how);
    for (DWORD i = 0; i < total; i += n) {
        DWORD m = total - i < part ? total - i : part, t = GetTickCount();
        check(WriteFile(h, data, m, &n, NULL) && n == m, "write");
        t = GetTickCount() - t;
        in += t;
        if (t > peak)
            peak = t;
        if (pause)
            work(pause);
    }
    DWORD t1 = GetTickCount();
    if (after)
        work(after);
    DWORD t2 = GetTickCount();
    check(FlushFileBuffers(h), "flush");
    DWORD t3 = GetTickCount();
    CloseHandle(h);
    wsprintfA(line, "WRITESPD %s all=%lu writes=%lu longest=%lu work_%lu=%lu flush=%lu\r\n", label, t1 - t0, in, peak, after, t2 - t1,
              t3 - t2);
    emit(line);
    Sleep(1500);                    /* the next one starts on a clean cache and a quiet disk */
}

static void small(DWORD count, DWORD bytes)
{
    char name[32], line[160];
    DWORD n, t0 = GetTickCount();
    for (DWORD i = 0; i < count; i++) {
        wsprintfA(name, "C:\\WSM\\F%lu.DAT", i);
        HANDLE h = file(name, CREATE_ALWAYS);
        check(WriteFile(h, data, bytes, &n, NULL) && n == bytes, "write");
        CloseHandle(h);
    }
    DWORD t1 = GetTickCount();
    work(1000);
    wsprintfA(line, "WRITESPD %lu files of %lu all=%lu work_1000=%lu\r\n", count, bytes, t1 - t0, GetTickCount() - t1);
    emit(line);
    Sleep(1500);
}

static void copy(const char *from, const char *to)
{
    char line[160];
    DWORD t = GetTickCount();
    check(CopyFileA(from, to, FALSE), "copy");
    wsprintfA(line, "WRITESPD copy 5 MB all=%lu\r\n", GetTickCount() - t);
    emit(line);
    Sleep(1500);
}

static void same(const char *name, DWORD seed, DWORD total, DWORD part)
{
    char line[160];
    HANDLE h = file(name, OPEN_EXISTING);
    DWORD n, wrong = 0;
    check(GetFileSize(h, NULL) == total, "size");
    for (DWORD i = 0; i < total; i += n) {
        check(ReadFile(h, back, sizeof back, &n, NULL) && n, "read");
        for (DWORD k = 0; k < n; k++)
            wrong += back[k] != at(seed, (i + k) % part);
    }
    CloseHandle(h);
    wsprintfA(line, "%s: %lu wrong bytes", name, wrong);
    check(!wrong, line);
}

static void verify(void)
{
    char name[32];
    same("C:\\WS1.DAT", 1, PICTURE * PICTURES, PICTURE);
    same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
    same("C:\\WS3.DAT", 5, BIG, 1024 * 1024);
    for (DWORD i = 0; i < 100; i++) {
        wsprintfA(name, "C:\\WSM\\F%lu.DAT", i);
        same(name, 6, 8192, 8192);
    }
}

static void save(void)
{
    DWORD n;
    HANDLE h = CreateFileA("C:\\WRITESPD.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, text, used, &n, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
}

/* the longest time this thread did not run, while on is set */
static volatile DWORD gap, ran;
static HANDLE on;
static DWORD WINAPI watch(void *arg)
{
    (void)arg;
    for (;;) {
        WaitForSingleObject(on, INFINITE);
        for (DWORD t; !WaitForSingleObject(on, 0); ran = t) {
            spin(loops_ms);         /* in its own code, where others can take over */
            t = GetTickCount();
            if (t - ran > gap)
                gap = t - ran;
        }
    }
    return 0;
}

static void watch_on(int busy)
{
    gap = 0;
    ran = GetTickCount();
    if (busy)
        SetEvent(on);
}

/* the longest gap since watch_on, with the time it has not run by now */
static DWORD watch_gap(int busy)
{
    DWORD g = gap, t = GetTickCount() - ran;
    return busy && t > g ? t : g;
}

static DWORD watch_off(int busy)
{
    DWORD g = watch_gap(busy);
    ResetEvent(on);
    return g;
}

/* The time to allocate and fill size bytes, *longest: to get the next 64 KiB */
static DWORD use(DWORD size, DWORD seed, DWORD *longest)
{
    DWORD t0 = GetTickCount(), last = t0, wrong = 0, t;
    DWORD *p = VirtualAlloc(NULL, size, MEM_COMMIT, PAGE_READWRITE);
    check(p != NULL, "VirtualAlloc");
    *longest = 0;
    for (DWORD k = 0; k < size / 4; k++) {
        p[k] = k * 2654435761u + seed;
        if (!((k + 1) & 16383)) {
            t = GetTickCount();
            if (t - last > *longest)
                *longest = t - last;
            last = t;
        }
    }
    t = GetTickCount() - t0;
    for (DWORD k = 0; k < size / 4; k++)
        wrong += p[k] != k * 2654435761u + seed;
    check(!wrong, "memory");
    check(VirtualFree(p, 0, MEM_RELEASE), "VirtualFree");
    return t;
}

static void write_big(int flush)
{
    DWORD n;
    HANDLE h = file("C:\\WS2.DAT", CREATE_ALWAYS);
    for (DWORD k = 0; k < BIG; k += n)
        check(WriteFile(h, data, 1024 * 1024, &n, NULL) && n == 1024 * 1024, "write");
    if (flush)
        check(FlushFileBuffers(h), "flush");
    CloseHandle(h);
}

/* A share of the machine's memory (in sixteenths) is used at once after 5 MB were
 * written, and for comparison (quiet) with nothing to write, alone or next to a
 * busy thread. Windows 98's cache does not grow again after a program has used
 * most of the memory: only the first turn after a start tells how it does with 5 MB in it. */
static void memory(DWORD share, int busy)
{
    char line[200];
    MEMORYSTATUS m;
    DWORD had, left, size, quiet, l0, l1, t0, t1, after, longest, longest2, during;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    had = m.dwAvailPhys;
    size = (((m.dwTotalPhys + 0xFFFFF) & ~0xFFFFFu) >> 4) * share;
    write_big(1);
    Sleep(1500);
    watch_on(busy);
    t0 = GetTickCount();
    write_big(0);
    t1 = GetTickCount();
    during = watch_gap(busy);
    GlobalMemoryStatus(&m);
    left = m.dwAvailPhys;
    gap = 0;
    after = use(size, share, &l1);
    longest = watch_off(busy);
    same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
    watch_on(busy);
    quiet = use(size, share + 1, &l0);
    longest2 = watch_off(busy);
    wsprintfA(line, "WRITESPD memory busy=%d free=%lu after=%lu writes=%lu gap=%lu use_%lu=%lu longest=%lu gap=%lu quiet=%lu longest=%lu gap=%lu\r\n",
              busy, had >> 10, left >> 10, t1 - t0, during, size >> 10, after, l1, longest, quiet, l0, longest2);
    emit(line);
}

static void memories(const char *a)
{
    static const BYTE share[] = { 4, 8, 10 };
    DWORD id, one = 0;
    int busy = 0;
    on = CreateEventA(NULL, TRUE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, watch, NULL, 0, &id));
    fill(5);
    for (; *a; a++) {
        if (*a >= '0' && *a <= '9')
            one = one * 10 + *a - '0';
        busy |= *a == '+';
    }
    if (one) {
        memory(one, busy);
        return;
    }
    for (busy = 0; busy < 2; busy++)
        for (DWORD i = 0; i < sizeof share; i++)
            memory(share[i], busy);
}

/* A white picture of rows lines of 4096 bytes, whose pages lie in the swap
 * file, is inverted, step lines a call */
static DWORD draw(HDC dc, const DWORD *bits, DWORD rows, DWORD step, DWORD *longest)
{
    DWORD t0 = GetTickCount(), last = t0, t, wrong = 0;
    *longest = 0;
    for (DWORD y = 0; y < rows; y += step) {
        check(PatBlt(dc, 0, (int)y, 1024, (int)step, DSTINVERT), "PatBlt");
        t = GetTickCount();
        if (t - last > *longest)
            *longest = t - last;
        last = t;
    }
    GdiFlush();
    t = last - t0;
    for (DWORD i = 0; i < rows * 1024; i += 512)
        wrong += (bits[i] & 0xFFFFFF) != 0;
    check(!wrong, "picture");
    return t;
}

static void tight(void)
{
    char line[200];
    MEMORYSTATUS m;
    BITMAPINFO bi;
    DWORD id, had, size, rows, one, whole, l1, l2, g1, g2, t0, during, *bits, *p;
    on = CreateEventA(NULL, TRUE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, watch, NULL, 0, &id));
    fill(5);
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    size = (((m.dwTotalPhys + 0xFFFFF) & ~0xFFFFFu) >> 4) * 10;
    rows = size / 2 / 4096;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = 1024;
    bi.bmiHeader.biHeight = -(LONG)rows;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    check(dc && bmp && SelectObject(dc, bmp), "CreateDIBSection");
    p = VirtualAlloc(NULL, size, MEM_COMMIT, PAGE_READWRITE);
    check(p != NULL, "VirtualAlloc");
    for (int busy = 0; busy < 2; busy++) {
        for (DWORD k = 0; k < size / 4; k++)
            p[k] = k * 2654435761u + busy;
        GlobalMemoryStatus(&m);
        had = m.dwAvailPhys;
        watch_on(busy);
        t0 = GetTickCount();
        write_big(0);
        t0 = GetTickCount() - t0;
        during = watch_off(busy);
        same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
        for (int turn = 0; turn < 2; turn++) {
            memset(bits, 0xFF, rows * 4096);
            for (DWORD k = 0; k < size / 4; k++)
                p[k] = k * 2654435761u + busy;      /* the picture goes out */
            Sleep(1500);
            watch_on(busy);
            if (!turn)
                one = draw(dc, bits, rows, 1, &l1), g1 = watch_off(busy);
            else
                whole = draw(dc, bits, rows, rows, &l2), g2 = watch_off(busy);
        }
        wsprintfA(line, "WRITESPD tight busy=%d kept=%lu free=%lu writes=%lu gap=%lu lines_%lu=%lu longest=%lu gap=%lu whole=%lu gap=%lu\r\n",
                  busy, size >> 10, had >> 10, t0, during, rows, one, l1, g1, whole, g2);
        emit(line);
        for (DWORD k = 0; k < size / 4; k++)
            check(p[k] == k * 2654435761u + busy, "memory kept");
    }
}

void __stdcall start(void)
{
    char line[100], *a = GetCommandLineA(), *how = a;
    int check_only = 0, quick = 0, all = 0, keep = 0;
    for (; *a; a++) {
        if (*a == ' ' && a[1] == 'v')
            check_only = 1;
        if (*a == ' ' && a[1] == 'q')
            quick = 1;
        if (*a == ' ' && a[1] == 'm')
            all = 1, how = a + 1;
        if (*a == ' ' && a[1] == 't')
            keep = 1;
    }
    if (check_only) {
        if (all || keep)
            same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
        else
            verify();
        emit("WRITESPD verify done\r\n");
        ExitProcess(0);
    }
    Sleep(4000);
    calibrate();
    if (all || keep) {
        if (keep)
            tight();
        else
            memories(how);
        save();
        emit("WRITESPD done\r\n");
        ExitProcess(0);
    }
    DWORD t = GetTickCount();
    work(1000);
    wsprintfA(line, "WRITESPD start work_1000=%lu\r\n", GetTickCount() - t);
    emit(line);
    CreateDirectoryA("C:\\WSM", NULL);
    fill(1);
    series("pictures 288000 work 180", "C:\\WS1.DAT", CREATE_ALWAYS, PICTURE * PICTURES, PICTURE, 180, 0);
    series("one picture", "C:\\WS0.DAT", CREATE_ALWAYS, PICTURE, PICTURE, 0, 500);
    if (!quick) {
        fill(2);
        series("5 MB by 4096", "C:\\WS2.DAT", CREATE_ALWAYS, BIG, 4096, 0, 1000);
        fill(3);
        series("5 MB by 32768", "C:\\WS2.DAT", CREATE_ALWAYS, BIG, 32768, 0, 1000);
        series("5 MB by 32768 then work", "C:\\WS4.DAT", CREATE_ALWAYS, BIG, 32768, 0, 10000);
        fill(4);
        series("5 MB by 65536 over", "C:\\WS2.DAT", OPEN_EXISTING, BIG, 65536, 0, 1000);
    }
    fill(5);
    series("5 MB by 1048576", "C:\\WS2.DAT", CREATE_ALWAYS, BIG, 1024 * 1024, 0, 1000);
    series("1 MB by 65536", "C:\\WS4.DAT", CREATE_ALWAYS, 1024 * 1024, 65536, 0, 1000);
    copy("C:\\WS2.DAT", "C:\\WS3.DAT");
    fill(6);
    small(100, 8192);
    verify();
    save();
    emit("WRITESPD done\r\n");
    ExitProcess(0);
}
