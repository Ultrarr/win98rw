/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03b. Request a normal worker exit during process attach. The worker
 * returns only after LoadLibrary has completed or rolled back. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define READY "H03OwnerReady"
#define STOP "H03OwnerStop"
#define LIMIT 12000

#ifdef H03_GATE_DLL
static DWORD detaches;

BOOL WINAPI entry(HINSTANCE module, DWORD why, LPVOID reserved)
{
    (void)module;
    (void)reserved;
    if (why == DLL_THREAD_DETACH)
        detaches++;
    if (why != DLL_PROCESS_ATTACH)
        return TRUE;
    char mode[4];
    if (GetEnvironmentVariableA("H03_OWNER", mode, sizeof mode) != 1)
        return FALSE;
    if (mode[0] == '0')
        return TRUE;
    /* Only this test DLL waits in attach. The coordinating thread must
     * not enter the loader until it has released the worker. */
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, READY);
    HANDLE stop = OpenEventA(SYNCHRONIZE, FALSE, STOP);
    BOOL ok = ready && stop && SetEvent(ready) &&
              WaitForSingleObject(stop, LIMIT) == WAIT_OBJECT_0;
    if (ready)
        CloseHandle(ready);
    if (stop)
        CloseHandle(stop);
    return ok && mode[0] == '1';
}

__declspec(dllexport) DWORD __cdecl Detaches(void) { return detaches; }
#else
#define TARGET "C:\\LDGATE.DLL"
static HANDLE ready, stop, logfile;
static HMODULE loaded;
static DWORD load_error;
static int trace;

static void log_line(const char *s)
{
    DWORD done, n = lstrlenA(s);
    if (trace)
        for (DWORD i = 0; i < n; i++)
            __asm__ volatile ("outb %0,$0xe9" :: "a"(s[i]));
    if (!WriteFile(logfile, s, n, &done, NULL) || done != n)
        ExitProcess(2);
}

static void check(int ok, DWORD line)
{
    if (!ok) {
        char text[96];
        wsprintfA(text, "LDOWNER FAIL line=%lu err=%lu\r\n", line, GetLastError());
        log_line(text);
        ExitProcess(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)

static DWORD WINAPI owner(void *unused)
{
    (void)unused;
    SetLastError(0);
    loaded = LoadLibraryA(TARGET);
    load_error = loaded ? 0 : GetLastError();
    return WaitForSingleObject(stop, 0) == WAIT_OBJECT_0 ? 41 : 42;
}

static DWORD detach_count(HMODULE m)
{
    DWORD (__cdecl *count)(void) = (void *)GetProcAddress(m, "Detaches");
    CHECK(count);
    return count();
}

static void run(int reject)
{
    CHECK(!GetModuleHandleA("LDGATE.DLL"));
    CHECK(ResetEvent(ready) && ResetEvent(stop));
    CHECK(SetEnvironmentVariableA("H03_OWNER", reject ? "2" : "1"));
    HANDLE t = CreateThread(NULL, 0, owner, NULL, 0, NULL);
    CHECK(t && WaitForSingleObject(ready, LIMIT) == WAIT_OBJECT_0);
    DWORD code;
    CHECK(WaitForSingleObject(t, 0) == WAIT_TIMEOUT);
    CHECK(GetExitCodeThread(t, &code) && code == STILL_ACTIVE);
    CHECK(SetEvent(stop));
    CHECK(WaitForSingleObject(t, LIMIT) == WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(t, &code) && code == 41);
    CHECK(CloseHandle(t));
    HMODULE visible = GetModuleHandleA("LDGATE.DLL");
    CHECK(loaded == visible && (!!loaded == !reject));
    DWORD count = loaded ? detach_count(loaded) : 0;
    char text[128];
    wsprintfA(text, "LDOWNER reject=%d exit=%lu error=%lu visible=%u detach=%lu\r\n",
              reject, code, load_error, !!visible, count);
    log_line(text);
    CHECK(load_error == (reject ? ERROR_DLL_INIT_FAILED : 0));
    CHECK(count == (reject ? 0u : 1u));
    if (loaded)
        CHECK(FreeLibrary(loaded));
    CHECK(!GetModuleHandleA("LDGATE.DLL"));
    CHECK(SetEnvironmentVariableA("H03_OWNER", "0"));
    HMODULE fresh = LoadLibraryA(TARGET);
    CHECK(fresh && GetModuleHandleA("LDGATE.DLL") == fresh && !detach_count(fresh));
    CHECK(FreeLibrary(fresh) && !GetModuleHandleA("LDGATE.DLL"));
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd);
    trace = n >= 3 && cmd[n-3] == ' ' && cmd[n-2] == '/' && (cmd[n-1] | 32) == 't';
    logfile = CreateFileA("C:\\LDOWNER.LOG", GENERIC_WRITE, FILE_SHARE_READ,
                          NULL, CREATE_ALWAYS, 0, NULL);
    if (logfile == INVALID_HANDLE_VALUE)
        ExitProcess(2);
    ready = CreateEventA(NULL, TRUE, FALSE, READY);
    stop = CreateEventA(NULL, TRUE, FALSE, STOP);
    CHECK(ready && stop);
    run(0);
    run(1);
    CHECK(CloseHandle(ready) && CloseHandle(stop));
    log_line("LDOWNER PASS\r\n");
    CloseHandle(logfile);
    ExitProcess(0);
}
#endif
