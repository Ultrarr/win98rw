/* SPDX-License-Identifier: GPL-2.0-or-later */
/* I06. Run MEMCHECK.EXE from [Startup] on a fresh copy of bench.img.
 * FM saves its panel settings in C:\BENCH\FM.INI on exit. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define DIR "C:\\BENCH"
#define CYCLES 10
static DWORD cycle, total, low, samples;

static void emit(const char *p)
{
    while (*p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p++));
}

static void check(BOOL ok, const char *what)
{
    if (!ok) {
        char line[128];
        wsprintfA(line, "MEMCHECK FAIL cycle=%lu step=%s error=%lu\r\n", cycle, what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static DWORD free_kb(void)
{
    MEMORYSTATUS m = { .dwLength = sizeof m };
    GlobalMemoryStatus(&m);
    check(m.dwTotalPhys && m.dwAvailPhys <= m.dwTotalPhys, "memory");
    if (!total)
        total = m.dwTotalPhys;
    check(total == m.dwTotalPhys, "physical size");
    return m.dwAvailPhys / 1024;
}

static DWORD sample(void)
{
    DWORD avail = free_kb();
    if (avail < low)
        low = avail;
    ++samples;
    return avail;
}

/* Sample on both waits, without another thread's stack or a busy loop.
 * A synchronous call can mask a shorter transient low. */
static void wait_for(HANDLE process, int starting)
{
    DWORD start = GetTickCount();
    for (;;) {
        DWORD result = starting ? WaitForInputIdle(process, 10) : WaitForSingleObject(process, 10);
        check(result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT, starting ? "input idle" : "exit");
        if (result == WAIT_OBJECT_0)
            return;
        sample();
        check((LONG)(GetTickCount() - start) < 30000, starting ? "startup timeout" : "exit timeout");
    }
}

static DWORD run_fm(void)
{
    char cmd[] = DIR "\\FM.EXE";
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    low = ~0u;
    samples = 0;
    check(!FindWindowA("FMMain", NULL), "existing FM");
    check(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, DIR, &si, &pi), "start");
    sample();
    wait_for(pi.hProcess, 1);
    DWORD start = GetTickCount();
    HWND w;
    while (!(w = FindWindowA("FMMain", NULL))) {
        check(WaitForSingleObject(pi.hProcess, 10) == WAIT_TIMEOUT &&
              (LONG)(GetTickCount() - start) < 30000, "FM window");
        sample();
    }
    DWORD pid = 0;
    check(GetWindowThreadProcessId(w, &pid) && pid == pi.dwProcessId, "FM owner");
    DWORD_PTR reply;
    check(SendMessageTimeoutA(w, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &reply) != 0, "WM_NULL");
    DWORD ready = sample();
    for (int i = 0; i < 10; ++i) {
        Sleep(10);
        sample();
    }
    check(GetWindowThreadProcessId(w, &pid) && pid == pi.dwProcessId &&
          PostMessageA(w, WM_CLOSE, 0, 0), "close");
    wait_for(pi.hProcess, 0);
    DWORD code;
    check(GetExitCodeProcess(pi.hProcess, &code) && code == 0, "exit status");
    check(CloseHandle(pi.hThread) && CloseHandle(pi.hProcess), "handles");
    Sleep(100);                     /* let the host reap the address space */
    DWORD after = free_kb();
    char line[160];
    wsprintfA(line, "MEMCHECK %s index=%lu samples=%lu ready_kb=%lu min_kb=%lu after_kb=%lu\r\n",
              cycle ? "cycle" : "warmup", cycle, samples, ready, low, after);
    emit(line);
    return after;
}

void WINAPI start(void)
{
    char line[160];
    Sleep(10000);
    DWORD idle = free_kb();
    wsprintfA(line, "MEMCHECK idle total_kb=%lu free_kb=%lu\r\n", total / 1024, idle);
    emit(line);
    DWORD warm = run_fm(), after = warm, minimum = ~0u;
    for (cycle = 1; cycle <= CYCLES; ++cycle) {
        after = run_fm();
        if (low < minimum)
            minimum = low;
    }
    wsprintfA(line, "MEMCHECK summary warm_kb=%lu min_kb=%lu after_kb=%lu retained_kb=%ld\r\n",
              warm, minimum, after, (LONG)warm - (LONG)after);
    emit(line);
    emit("MEMCHECK done\r\n");
    ExitProcess(0);
}
