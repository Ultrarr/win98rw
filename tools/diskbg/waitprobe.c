/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02/H03: measure a ready peer and a periodic thread during synchronous
 * writes and loads. Run on a disposable disk in QEMU with debugcon. */
#include <windows.h>

struct shared {
#ifdef WAIT_TSC
    volatile DWORD scale;
#endif
    volatile DWORD ready, stop, active, seen, rounds, gap, last;
};
static struct shared *s;
static HANDLE attach, ready;
static volatile DWORD quit, ticks, late, contender_ms, contender_ok;
static unsigned char buf[32768];
static const char path[] = "C:\\WAITPROB.TMP";
static const char dll[] = "C:\\WAITDLL.DLL";

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok)
{
    if (!ok) {
        char line[80];
        wsprintfA(line, "WAITPROBE FAIL error=%lu\r\n", GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

/* GetTickCount may move back a tick between threads. Ignore a stale
 * sample instead of treating it as a four-billion-ms stall. */
static DWORD since(DWORD now, DWORD last)
{
    return (LONG)(now - last) > 0 ? now - last : 0;
}

#ifdef WAIT_TSC
#ifndef WAIT_COLD
#error WAIT_TSC uses the cold disk fixture
#endif
/* Diagnostic only. Calibrate once before requesting 1 ms timer ticks.
 * All participants use the same scale, including the peer process. */
static int cpu_has_tsc(void)
{
    unsigned long f0, f1, a, b, c, d;
    /* CPUID exists when EFLAGS.ID can be toggled */
    __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %0; pushl %0; popfl;"
                      "pushfl; popl %0; pushl %1; popfl" : "=&r"(f0), "=&r"(f1));
    if (!((f0 ^ f1) & 0x200000))
        return 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    return (d >> 4) & 1;
}

static unsigned long long counter(void)
{
    DWORD lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return ((unsigned long long)hi << 32) | lo;
}

static DWORD clock_ms(void)
{
    return (DWORD)(counter() / s->scale);
}

static DWORD system_start;
#else
#define clock_ms GetTickCount
#endif

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = clock_ms();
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
    while (!quit) {
        DWORD t = clock_ms();
        Sleep(10);
        DWORD dt = since(clock_ms(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

static DWORD WINAPI contender(void *arg)
{
    SetEvent(ready);
    if (WaitForSingleObject(attach, 5000) == WAIT_OBJECT_0) {
        DWORD t = clock_ms();
        HMODULE h = LoadLibraryA(dll);
        contender_ms = clock_ms() - t;
        contender_ok = h && FreeLibrary(h);
    }
    return 0;
}

static DWORD begin(void)
{
    s->seen = 0;
    s->last = clock_ms();
    s->active = 1;
    DWORD deadline = clock_ms();
    while (!s->seen) {
        check(clock_ms() - deadline < 5000);
        Sleep(1);
    }
    s->rounds = s->gap = 0;
    ticks = late = 0;
    s->last = clock_ms();
#ifdef WAIT_TSC
    system_start = GetTickCount();
#endif
    return s->last;
}

static void end(const char *label, DWORD start, DWORD units)
{
    DWORD now = clock_ms();
#ifdef WAIT_TSC
    DWORD sys = since(GetTickCount(), system_start);
#endif
    s->active = 0;
    DWORD tail = since(now, s->last);
    DWORD count = s->rounds, gap = s->gap;
    /* Let the ticker report the last wake even if the call blocked it. */
    Sleep(20);
    char line[180];
#ifdef WAIT_TSC
    wsprintfA(line, "WAITPROBE %s ms=%lu units=%lu peer=%lu gap_ms=%lu ticks=%lu late_ms=%lu ticks_ms=%lu\r\n",
              label, since(now, start), units, count, tail > gap ? tail : gap, ticks, late, sys);
#else
    wsprintfA(line, "WAITPROBE %s ms=%lu units=%lu peer=%lu gap_ms=%lu ticks=%lu late_ms=%lu\r\n",
              label, since(now, start), units, count, tail > gap ? tail : gap, ticks, late);
#endif
    emit(line);
}

static void writes(DWORD blocks, const char *label)
{
    DWORD n;
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    check(h != INVALID_HANDLE_VALUE);
    DWORD t = begin();
    for (DWORD i = 0; i < blocks; ++i) {
        buf[0] = (unsigned char)i;
        check(WriteFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf);
    }
    end(label, t, blocks * sizeof buf);
    t = begin();
    check(FlushFileBuffers(h));
    end(blocks == 1 ? "flush_small" : "flush_large", t, blocks * sizeof buf);
    CloseHandle(h);
    h = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE && GetFileSize(h, NULL) == blocks * sizeof buf);
    for (DWORD i = 0; i < blocks; ++i) {
        check(ReadFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf && buf[0] == i);
        for (DWORD j = 1; j < sizeof buf; ++j)
            check(buf[j] == (unsigned char)j);
    }
    CloseHandle(h);
    check(DeleteFileA(path));
}

static void profile(void)
{
    const char ini[] = "C:\\WAITPROB.INI";
    HANDLE h = CreateFileA(ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    check(h != INVALID_HANDLE_VALUE);
    DWORD n;
    for (DWORD i = 0; i < sizeof buf; ++i)
        buf[i] = i % 64 == 63 ? '\n' : i % 64 ? 'x' : ';';
    for (int i = 0; i < 16; ++i)
        check(WriteFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf);
    static const char tail[] = "\r\n[probe]\r\nvalue=ok\r\n";
    check(WriteFile(h, tail, sizeof tail - 1, &n, NULL) && n == sizeof tail - 1);
    check(FlushFileBuffers(h));
    CloseHandle(h);
#ifdef WAIT_COLD
    /* The fresh INI fits the cache on a 20 MiB machine. Displace it
     * with small cached transfers outside the timed interval. Confirm
     * misses in a separate KFS_WAIT_TRACE build. */
    h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    check(h != INVALID_HANDLE_VALUE);
    for (int i = 0; i < 64; ++i)
        check(WriteFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf);
    check(FlushFileBuffers(h));
    CloseHandle(h);
    check(DeleteFileA(path));
    emit("WAITPROBE displaced bytes=2097152\r\n");
#endif
    char value[16];
    DWORD t = begin();
    check(GetPrivateProfileStringA("probe", "value", "", value, sizeof value, ini) == 2 &&
          !lstrcmpA(value, "ok"));
    end("ini", t, 16 * sizeof buf + sizeof tail - 1);
    check(DeleteFileA(ini));
}

static DWORD free_kb(void)
{
    MEMORYSTATUS mem = { .dwLength = sizeof mem };
    GlobalMemoryStatus(&mem);
    return mem.dwAvailPhys / 1024;
}

static void loads(int count, const char *label)
{
    DWORD t = begin();
    for (int i = 0; i < count; ++i) {
        HMODULE h = LoadLibraryA(dll);
        check(h && FreeLibrary(h));
    }
    end(label, t, count);
}

void WINAPI start(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "WaitPeer");
    check(map != NULL);
    s = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096);
    check(s != NULL);
    if (lstrcmpiA(GetCommandLineA(), "WAITPROB.EXE peer") == 0) {
        peer();
        ExitProcess(0);
    }
    emit("WAITPROBE start\r\n");
#ifdef WAIT_TSC
    {
        check(cpu_has_tsc());
        DWORD tick = GetTickCount();
        while (GetTickCount() == tick)
            ;
        tick = GetTickCount();
        unsigned long long tsc0 = counter();
        while (GetTickCount() - tick < 1000)
            ;
        s->scale = (DWORD)((counter() - tsc0) / (GetTickCount() - tick));
        check(s->scale > 0);
        char line[80];
        wsprintfA(line, "WAITCLOCK tsc_per_ms=%lu\r\n", s->scale);
        emit(line);
    }
#endif
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "WAITPROB.EXE peer";
    check(CreateProcessA("C:\\WAITPROB.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    DWORD deadline = clock_ms();
    while (!s->ready) {
        check(clock_ms() - deadline < 5000);
        Sleep(1);
    }
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    if (period)
        ((UINT (WINAPI *)(UINT))period)(1);
    HANDLE tick = CreateThread(NULL, 0, ticker, NULL, 0, NULL);
    check(tick && SetThreadPriority(tick, THREAD_PRIORITY_TIME_CRITICAL));
    DWORD t = begin();
    Sleep(250);
    end("idle", t, 0);
    for (DWORD j = 0; j < sizeof buf; ++j)
        buf[j] = (unsigned char)j;
    writes(1, "small");
    writes(64, "large");
    profile();
    check(SetEnvironmentVariableA("WAIT_HOLD", "0"));
    loads(1, "first");
    loads(100, "warm");
    DWORD before = free_kb(), low = before;
    for (int i = 0; i < 10; ++i) {
        HMODULE h = LoadLibraryA(dll);
        check(h != NULL);
        DWORD sample = free_kb();
        if (sample < low)
            low = sample;
        check(FreeLibrary(h));
    }
    char memory[120];
    wsprintfA(memory, "WAITPROBE memory before_kb=%lu loaded_min_kb=%lu after_kb=%lu\r\n",
              before, low, free_kb());
    emit(memory);
    ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    attach = CreateEventA(NULL, TRUE, FALSE, "WaitAttach");
    check(attach && SetEnvironmentVariableA("WAIT_HOLD", "1"));
    HANDLE c = CreateThread(NULL, 0, contender, NULL, 0, NULL);
    check(c && ready && WaitForSingleObject(ready, 5000) == WAIT_OBJECT_0);
    t = begin();
    HMODULE held = LoadLibraryA(dll);
    check(held != NULL);
    end("hold", t, 1);
    check(WaitForSingleObject(c, 6000) == WAIT_OBJECT_0 && contender_ok);
    char line[80];
    check(FreeLibrary(held));
    wsprintfA(line, "WAITPROBE contender ms=%lu\r\n", contender_ms);
    emit(line);
    s->stop = quit = 1;
    check(WaitForSingleObject(tick, 5000) == WAIT_OBJECT_0);
    check(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(ready);
    CloseHandle(attach);
    CloseHandle(tick);
    CloseHandle(c);
    UnmapViewOfFile(s);
    CloseHandle(map);
    emit("WAITPROBE done\r\n");
    ExitProcess(0);
}
