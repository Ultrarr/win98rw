/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03: how long first loads of DLLs and a program start hold the others up.
 * A peer process counts and a high-priority thread sleeps 10 ms at a time,
 * as in WAITPROB. Run through scripts/loadgap.sh on a disposable disk.
 *
 * -DLG_DLL: a DLL with 128 KiB of pointers, so loading it anywhere but at
 * its base touches every page. -DLG_EXE: a program that imports one. */
#include <windows.h>

#ifdef LG_DLL
static int one;
#define P4 &one, &one, &one, &one
#define P64 P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4, P4
#define P1K P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64, P64
static int *table[32768] = {
    P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K,
    P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K, P1K,
};

/* how many of the pointers are right: 32768 */
__declspec(dllexport) int lg_check(void)
{
    int n = 0;
    for (int i = 0; i < 32768; i++)
        n += *(int *volatile *)&table[i] == &one;
    return n;
}

BOOL WINAPI entry(HINSTANCE module, DWORD why, LPVOID reserved)
{
    (void)module; (void)reserved;
    if (why == DLL_PROCESS_ATTACH)
        one = GetTickCount() != 0;
    return TRUE;
}
#elif defined(LG_EXE)
__declspec(dllimport) int lg_check(void);
void WINAPI start(void) { ExitProcess(lg_check() == 32768 ? 77 : 1); }
#else

struct shared { volatile DWORD ready, stop, active, seen, rounds, gap, last; };
static struct shared *s;
static volatile DWORD quit, ticks, late;

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[160];
        wsprintfA(line, "LOADGAP FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static DWORD since(DWORD now, DWORD last) { return (LONG)(now - last) > 0 ? now - last : 0; }

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = GetTickCount();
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
    (void)arg;
    while (!quit) {
        DWORD t = GetTickCount();
        Sleep(10);
        DWORD dt = since(GetTickCount(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

static DWORD begin(void)
{
    s->seen = 0;
    s->last = GetTickCount();
    s->active = 1;
    while (!s->seen)
        Sleep(1);
    s->rounds = s->gap = 0;
    ticks = late = 0;
    return s->last = GetTickCount();
}

static void end(const char *label, DWORD start)
{
    DWORD now = GetTickCount();
    s->active = 0;
    DWORD tail = since(now, s->last), gap = s->gap, count = s->rounds;
    Sleep(20);                  /* the ticker reports its last wake */
    char line[160];
    wsprintfA(line, "LOADGAP %s ms=%lu gap_ms=%lu late_ms=%lu peer=%lu\r\n", label, since(now, start),
              tail > gap ? tail : gap, late, count);
    emit(line);
}

static HMODULE load(const char *label, const char *name)
{
    DWORD t = begin();
    HMODULE h = LoadLibraryA(name);
    end(label, t);
    check(h != NULL, name);
    return h;
}

static void right(HMODULE h)
{
    int (*f)(void) = (int (*)(void))GetProcAddress(h, "lg_check");
    check(f && f() == 32768, "lg_check");
}

static void run(const char *label, const char *path, DWORD want)
{
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 0, t = begin();
    BOOL ok = CreateProcessA(path, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    if (ok) {
        if (want)
            WaitForSingleObject(pi.hProcess, 20000);
        else
            WaitForInputIdle(pi.hProcess, 20000);
    }
    end(label, t);
    check(ok, path);
    if (!want)
        TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 5000);
    GetExitCodeProcess(pi.hProcess, &code);
    check(code == want, "exit code");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static DWORD WINAPI loader(void *name)
{
    /* not a tail call: a call that returns into KERNEL32 does not wait */
    volatile DWORD h = (DWORD)LoadLibraryA(name);
    return h;
}

/* A thread and a program ended while the disk is read for their load:
 * nothing may stay open or loaded, and the next load works. The disk is
 * slow enough that ms after the start neither has got further. */
static void ended(DWORD ms)
{
    static const char dll[] = "C:\\LGKILL.DLL", exe[] = "C:\\LGKILL.EXE";
    HANDLE t = CreateThread(NULL, 0, loader, (void *)dll, 0, NULL);
    Sleep(ms);
    DWORD code = 0;
    check(t && GetExitCodeThread(t, &code) && code == STILL_ACTIVE, "thread done too early");
    check(!GetModuleHandleA(dll), "loaded already");
    check(TerminateThread(t, 55) && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0, "end thread");
    CloseHandle(t);
    /* two at once: one module, a reference each */
    t = CreateThread(NULL, 0, loader, (void *)dll, 0, NULL);
    HMODULE h = LoadLibraryA(dll);
    check(h && t && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(t, &code) &&
          code == (DWORD)h, "two loads after the end");
    CloseHandle(t);
    check(FreeLibrary(h) && GetModuleHandleA(dll) == h, "one reference left");
    right(h);
    check(FreeLibrary(h) && !GetModuleHandleA(dll), "free after the end");
    check(DeleteFileA(dll), "a handle of the DLL is left");
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    check(CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), exe);
    Sleep(ms);
    check(TerminateProcess(pi.hProcess, 56) && WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0, "end program");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Sleep(50);
    check(DeleteFileA(exe), "a handle of the program is left");
    emit("LOADGAP ended ok\r\n");
}

void WINAPI start(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "LoadGap");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    if (lstrcmpiA(GetCommandLineA(), "LOADGAP.EXE peer") == 0) {
        peer();
        ExitProcess(0);
    }
    emit("LOADGAP start\r\n");
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "LOADGAP.EXE peer";
    check(CreateProcessA("C:\\LOADGAP.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "peer");
    while (!s->ready)
        Sleep(1);
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    check(period != NULL, "WINMM");
    ((UINT (WINAPI *)(UINT))period)(1);
    HANDLE tick = CreateThread(NULL, 0, ticker, NULL, 0, NULL);
    check(tick && SetThreadPriority(tick, THREAD_PRIORITY_TIME_CRITICAL), "ticker");
    Sleep(2000);                /* the desktop has settled */
    DWORD t = begin();
    Sleep(250);
    end("idle", t);
    HMODULE a = load("own", "C:\\LGONE.DLL"), b = load("moved", "C:\\LGTWO.DLL");
    check(a != b, "one place for two");
    right(a);
    right(b);
    check(FreeLibrary(b), "free");
    load("system", "DSOUND.DLL");
    load("tree", "COMDLG32.DLL");
    run("start", "C:\\LGEXE.EXE", 77);
    run("start2", "C:\\LGEXE.EXE", 77);     /* the same, all of it in the cache */
    run("fm", "C:\\BENCH\\FM.EXE", 0);
    run("fm2", "C:\\BENCH\\FM.EXE", 0);
    check(FreeLibrary(load("third", "C:\\LGTHREE.DLL")), "free");
    t = begin();
    for (int i = 0; i < 100; i++) {
        HMODULE h = LoadLibraryA("C:\\LGTHREE.DLL");
        check(h && FreeLibrary(h), "warm");
    }
    end("warm", t);
    check(FreeLibrary(a), "free");
    ended(5);
    s->stop = quit = 1;
    WaitForSingleObject(pi.hProcess, 5000);
    emit("LOADGAP done\r\n");
    ExitProcess(0);
}
#endif
