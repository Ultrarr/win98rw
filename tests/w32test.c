/* W32TEST.EXE - a Win32 console program for win98rw's KERNEL32.DLL:
 * console output, command line, heap, VirtualAlloc, files, modules and
 * GetProcAddress, environment, version, time, processes, threads and
 * synchronisation. Built with -nostdlib so it
 * imports only KERNEL32. Prints "W32TEST: PASS"; the exit code is the
 * number of the failed check, 0 = pass. With /T the output also goes to
 * the QEMU debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int testmode;
static HANDLE out;
static volatile int marker;     /* each process has its own copy */

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("W32TEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}

/* ------------------------------------------------------------ threads */

static DWORD tls_slot;
static volatile LONG counter, spins, stop;
static HANDLE ev_go, ev_done, mtx;
static CRITICAL_SECTION cs;

static DWORD WINAPI th_basic(LPVOID p)
{
    if (TlsGetValue(tls_slot) != NULL)
        return 1;                   /* a new thread's slots start empty */
    TlsSetValue(tls_slot, (LPVOID)0x5678);
    Sleep(1);
    if (TlsGetValue(tls_slot) != (LPVOID)0x5678)
        return 2;
    return (DWORD)p + 1;
}

static DWORD WINAPI th_event(LPVOID p)
{
    if (WaitForSingleObject(ev_go, 5000) != WAIT_OBJECT_0)
        return 1;
    SetEvent(ev_done);
    return 0;
}

static DWORD WINAPI th_locked(LPVOID p)
{
    for (int i = 0; i < 200; i++) {
        if (p) {
            WaitForSingleObject(mtx, INFINITE);
        } else
            EnterCriticalSection(&cs);
        LONG v = counter;
        if (!(i & 7))
            Sleep(0);               /* another thread runs while we hold it */
        counter = v + 1;
        if (p)
            ReleaseMutex(mtx);
        else
            LeaveCriticalSection(&cs);
    }
    return 0;
}

static DWORD WINAPI th_busy(LPVOID p)
{
    while (!stop)                   /* no calls: only the timer takes the CPU */
        spins++;
    return 5;
}

static DWORD WINAPI th_exit(LPVOID p)
{
    ExitThread(7);
    return 0;
}

static void threads_test(void)
{
    DWORD id = 0, code = 0;
    tls_slot = TlsAlloc();
    TlsSetValue(tls_slot, (LPVOID)0x1111);
    HANDLE h = CreateThread(NULL, 0, th_basic, (LPVOID)40, 0, &id);
    if (!h || !id || id == GetCurrentThreadId())
        fail(29, "CreateThread");
    if (WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) || code != 41)
        fail(30, "a thread's exit code (1, 2: its TLS)");
    if (TlsGetValue(tls_slot) != (LPVOID)0x1111)
        fail(31, "TLS of another thread");
    CloseHandle(h);

    /* events: the thread waits for one and sets another */
    ev_go = CreateEventA(NULL, FALSE, FALSE, NULL);
    ev_done = CreateEventA(NULL, TRUE, FALSE, NULL);
    h = CreateThread(NULL, 0, th_event, NULL, 0, NULL);
    if (WaitForSingleObject(ev_done, 20) != WAIT_TIMEOUT)
        fail(32, "an event that is not set");
    SetEvent(ev_go);
    if (WaitForSingleObject(ev_done, 5000) != WAIT_OBJECT_0 || WaitForSingleObject(ev_done, 0) != WAIT_OBJECT_0)
        fail(33, "SetEvent");
    if (WaitForSingleObject(ev_go, 0) != WAIT_TIMEOUT)
        fail(34, "an auto-reset event stays set");
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    CloseHandle(ev_go);
    CloseHandle(ev_done);

    /* a mutex and a critical section: two threads count together */
    mtx = CreateMutexA(NULL, FALSE, NULL);
    InitializeCriticalSection(&cs);
    for (int m = 0; m < 2; m++) {
        counter = 0;
        HANDLE t[2];
        for (int i = 0; i < 2; i++)
            t[i] = CreateThread(NULL, 0, th_locked, (LPVOID)m, 0, NULL);
        if (WaitForMultipleObjects(2, t, TRUE, 10000) > WAIT_OBJECT_0 + 1 || counter != 400)
            fail(35 + m, m ? "mutex" : "critical section");
        CloseHandle(t[0]);
        CloseHandle(t[1]);
    }
    DeleteCriticalSection(&cs);
    CloseHandle(mtx);

    /* a semaphore counts */
    HANDLE sem = CreateSemaphoreA(NULL, 0, 2, NULL);
    LONG prev = -1;
    if (!ReleaseSemaphore(sem, 2, &prev) || prev != 0 || ReleaseSemaphore(sem, 1, NULL) ||
        WaitForSingleObject(sem, 0) != WAIT_OBJECT_0 || WaitForSingleObject(sem, 0) != WAIT_OBJECT_0 ||
        WaitForSingleObject(sem, 0) != WAIT_TIMEOUT)
        fail(37, "semaphore");
    CloseHandle(sem);

    /* a thread that never calls anything gives the CPU back on the timer */
    h = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    Sleep(60);
    stop = 1;
    if (!spins || WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) || code != 5)
        fail(38, "preemption of a busy thread");
    CloseHandle(h);

    /* CREATE_SUSPENDED, ResumeThread, ExitThread */
    spins = 0;
    stop = 0;
    h = CreateThread(NULL, 0, th_busy, NULL, CREATE_SUSPENDED, NULL);
    Sleep(30);
    if (spins)
        fail(39, "a suspended thread ran");
    ResumeThread(h);
    Sleep(30);
    stop = 1;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    h = CreateThread(NULL, 0, th_exit, NULL, 0, NULL);
    HANDLE two[2] = { h, CreateEventA(NULL, TRUE, FALSE, NULL) };
    if (!spins || WaitForMultipleObjects(2, two, FALSE, 5000) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(h, &code) || code != 7)
        fail(40, "ResumeThread, ExitThread");
    CloseHandle(two[0]);
    CloseHandle(two[1]);

    LONG v = 5;
    if (InterlockedIncrement(&v) != 6 || InterlockedExchange(&v, 9) != 6 ||
        InterlockedCompareExchange(&v, 3, 9) != 9 || v != 3 || InterlockedExchangeAdd(&v, 4) != 3 || v != 7)
        fail(41, "Interlocked calls");
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA();
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
    int child = 0;
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 'c' && p[2] >= '0' && p[2] <= '9')
            child = p[2] - '0' + 1;
    if (child) {
        /* a child process: its own image at the same base, its own data */
        char m[] = "W32TEST: child 0 running\r\n";
        m[15] = (char)('0' + child - 1);
        say(m);
        int bad = marker != 0 || GetModuleHandleA(NULL) != (HMODULE)0x400000;
        marker = child;
        char *h = HeapAlloc(GetProcessHeap(), 0, 5000);
        if (!h)
            bad = 1;
        Sleep(30);                  /* the parent and the other child run */
        if (marker != child)
            bad = 1;
        ExitProcess(bad ? 99 : 40 + (UINT)child);
    }
    say("W32TEST: Win32 console program running\r\n");
    if (!out || out == INVALID_HANDLE_VALUE)
        fail(1, "GetStdHandle");

    /* heap */
    HANDLE ph = GetProcessHeap();
    char *a = HeapAlloc(ph, HEAP_ZERO_MEMORY, 100000);
    char *b = HeapAlloc(ph, 0, 33);
    if (!a || !b || a[99999] != 0)
        fail(2, "HeapAlloc");
    for (int i = 0; i < 100000; i++)
        a[i] = (char)i;
    a = HeapReAlloc(ph, 0, a, 200000);
    if (!a || a[99999] != (char)99999 || HeapSize(ph, 0, a) != 200000)
        fail(3, "HeapReAlloc");
    HeapFree(ph, 0, a);
    HeapFree(ph, 0, b);

    /* VirtualAlloc: reserve, then commit inside */
    char *v = VirtualAlloc(NULL, 0x100000, MEM_RESERVE, PAGE_READWRITE);
    if (!v || ((DWORD)v & 0xFFF))
        fail(4, "VirtualAlloc reserve");
    char *c = VirtualAlloc(v + 0x2000, 0x1000, MEM_COMMIT, PAGE_READWRITE);
    if (c != v + 0x2000)
        fail(5, "VirtualAlloc commit");
    c[0] = 1;
    c[0xFFF] = 2;
    if (!VirtualFree(v, 0, MEM_RELEASE))
        fail(6, "VirtualFree");

    /* files */
    HANDLE f = CreateFileA("W32TEST.TMP", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        fail(7, "CreateFile");
    DWORD n;
    if (!WriteFile(f, "hello, win98rw", 14, &n, NULL) || n != 14)
        fail(8, "WriteFile");
    if (GetFileSize(f, NULL) != 14 || SetFilePointer(f, 7, NULL, FILE_BEGIN) != 7)
        fail(9, "GetFileSize/SetFilePointer");
    char rb[16] = { 0 };
    if (!ReadFile(f, rb, 16, &n, NULL) || n != 7 || rb[0] != 'w' || rb[6] != 'w')
        fail(10, "ReadFile");
    CloseHandle(f);
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA("W32TEST.TMP", &fd);
    if (fh == INVALID_HANDLE_VALUE || fd.nFileSizeLow != 14)
        fail(11, "FindFirstFile");
    FindClose(fh);
    if (!DeleteFileA("W32TEST.TMP") || GetFileAttributesA("W32TEST.TMP") != INVALID_FILE_ATTRIBUTES)
        fail(12, "DeleteFile");

    /* modules */
    HMODULE k = GetModuleHandleA("kernel32.dll");
    if ((DWORD)k != 0xBFF70000)
        fail(13, "GetModuleHandle(KERNEL32) is not at BFF70000");
    typedef DWORD (WINAPI *tick_t)(void);
    tick_t t = (tick_t)GetProcAddress(k, "GetTickCount");
    if (!t || (void *)t != (void *)GetTickCount || GetProcAddress(k, "NoSuchFunction"))
        fail(14, "GetProcAddress");
    char path[MAX_PATH];
    if (!GetModuleFileNameA(NULL, path, sizeof path) || !len(path))
        fail(15, "GetModuleFileName");
    if (GetModuleHandleA(NULL) != (HMODULE)0x400000)
        fail(16, "GetModuleHandle(NULL)");

    /* environment, version, time */
    char ev[64];
    if (!GetEnvironmentVariableA("BLASTER", ev, sizeof ev) || ev[0] != 'A')
        fail(17, "GetEnvironmentVariable");
    if ((GetVersion() & 0x8000FFFF) != 0x80000A04)
        fail(18, "GetVersion is not Windows 98");
    DWORD t0 = GetTickCount();
    Sleep(120);
    if (GetTickCount() - t0 < 100)
        fail(19, "Sleep/GetTickCount");
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (st.wYear < 1980 || st.wMonth < 1 || st.wMonth > 12)
        fail(20, "GetLocalTime");

    /* TLS and the TIB */
    DWORD ti = TlsAlloc();
    TlsSetValue(ti, (LPVOID)0x1234);
    if (ti == TLS_OUT_OF_INDEXES || TlsGetValue(ti) != (LPVOID)0x1234)
        fail(21, "TLS");
    DWORD self, seh;
    __asm__ volatile("movl %%fs:0x18, %0\n movl %%fs:0, %1" : "=r"(self), "=r"(seh));
    if (!self || seh != 0xFFFFFFFF)
        fail(22, "TIB at FS");

    /* processes: two children of this program run beside each other */
    marker = 77;
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi[2];
    char line[2][32] = { "W32TEST.EXE /C1", "W32TEST.EXE /C2" };
    if (testmode)
        line[0][15] = line[1][15] = ' ', line[0][16] = line[1][16] = '/', line[0][17] = line[1][17] = 'T';
    for (int i = 0; i < 2; i++)
        if (!CreateProcessA(NULL, line[i], NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi[i]))
            fail(23, "CreateProcessA of a Win32 program");
    DWORD code = 0;
    if (!GetExitCodeProcess(pi[0].hProcess, &code) || code != STILL_ACTIVE ||
        WaitForSingleObject(pi[0].hProcess, 0) != WAIT_TIMEOUT)
        fail(24, "a new process is not running");
    if (pi[0].dwProcessId == pi[1].dwProcessId || pi[0].dwProcessId == GetCurrentProcessId())
        fail(25, "process ids");
    for (int i = 0; i < 2; i++) {
        if (WaitForSingleObject(pi[i].hProcess, INFINITE) != WAIT_OBJECT_0)
            fail(26, "WaitForSingleObject on a process");
        if (!GetExitCodeProcess(pi[i].hProcess, &code) || code != 42 + (DWORD)i)
            fail(27, "a child's exit code (99: it saw our memory)");
        CloseHandle(pi[i].hThread);
        CloseHandle(pi[i].hProcess);
    }
    if (marker != 77)
        fail(28, "a child changed our memory");

    threads_test();

    say("W32TEST: PASS\r\n");
    ExitProcess(0);
}
