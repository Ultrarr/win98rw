/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long a program waits when it writes files, and what the writing costs
 * the work it does next. The same program runs on Windows 98 SE
 * (docs/testing/win32.md, "Writing files"). Files go to C:\WS*.DAT, results to
 * port E9h and C:\WRITESPD.LOG. "WRITESPD verify" reads the files after a
 * restart, "WRITESPD quick" leaves out the slower half. "WRITESPD memory" only
 * writes 5 MB and at once uses all the memory that is free, three times
 * ("verify memory" reads its file). */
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

/* the longest time this thread did not run */
static volatile DWORD gap;
static DWORD WINAPI watch(void *arg)
{
    (void)arg;
    for (DWORD last = GetTickCount(), t;; last = t) {
        spin(loops_ms);             /* in its own code, where others can take over */
        t = GetTickCount();
        if (t - last > gap)
            gap = t - last;
    }
    return 0;
}

static void memory(void)
{
    DWORD id;
    CloseHandle(CreateThread(NULL, 0, watch, NULL, 0, &id));
    char line[200];
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    fill(5);
    for (DWORD i = 0; i < 3; i++) {
        GlobalMemoryStatus(&m);
        DWORD had = m.dwAvailPhys, n, wrong = 0, t0 = GetTickCount();
        HANDLE h = file("C:\\WS2.DAT", CREATE_ALWAYS);
        for (DWORD k = 0; k < BIG; k += n)
            check(WriteFile(h, data, 1024 * 1024, &n, NULL) && n == 1024 * 1024, "write");
        CloseHandle(h);
        DWORD t1 = GetTickCount();
        GlobalMemoryStatus(&m);
        DWORD left = m.dwAvailPhys, size = (left > 1024 * 1024 ? left - 524288 : 524288) & ~4095u;
        gap = 0;
        DWORD *p = VirtualAlloc(NULL, size, MEM_COMMIT, PAGE_READWRITE);
        check(p != NULL, "VirtualAlloc");
        for (DWORD k = 0; k < size / 4; k++)
            p[k] = k * 2654435761u + i;
        DWORD t2 = GetTickCount(), longest = gap;
        for (DWORD k = 0; k < size / 4; k++)
            wrong += p[k] != k * 2654435761u + i;
        check(!wrong, "memory");
        same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
        check(VirtualFree(p, 0, MEM_RELEASE), "VirtualFree");
        wsprintfA(line, "WRITESPD memory free=%lu after=%lu writes=%lu use_%lu=%lu gap=%lu\r\n", had >> 10, left >> 10, t1 - t0,
                  size >> 10, t2 - t1, longest);
        emit(line);
        Sleep(i ? 0 : 3000);        /* the second time the last changes may still wait */
    }
}

void __stdcall entry(void)
{
    char line[100], *a = GetCommandLineA();
    int check_only = 0, quick = 0, all = 0;
    for (; *a; a++) {
        if (*a == ' ' && a[1] == 'v')
            check_only = 1;
        if (*a == ' ' && a[1] == 'q')
            quick = 1;
        if (*a == ' ' && a[1] == 'm')
            all = 1;
    }
    if (check_only) {
        if (all)
            same("C:\\WS2.DAT", 5, BIG, 1024 * 1024);
        else
            verify();
        emit("WRITESPD verify done\r\n");
        ExitProcess(0);
    }
    Sleep(4000);
    calibrate();
    if (all) {
        memory();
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
    HANDLE h = CreateFileA("C:\\WRITESPD.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, text, used, &t, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
    emit("WRITESPD done\r\n");
    ExitProcess(0);
}
