/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03b. External counts survive unload. Only one actor changes them at
 * a time, and the parent observes the child's final detach after exit. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE log_file, counter[4];
static int trace, delay;
static const char *const events[] = { "LfAttach", "LfReject", "LfDetach", "LfWake" };
static const char priv[] = "C:\\LFPRIV.DLL", shared[] = "C:\\LFSHARE.DLL";
static const char bad[] = "C:\\LFBAD.DLL", need[] = "C:\\LFNEED.DLL";
typedef int (__cdecl *count_fn)(void);
static HMODULE visible(const char *path) { return GetModuleHandleA(path + 3); }

static void emit(const char *line)
{
    DWORD len = lstrlenA(line), done;
    if (trace)
        for (DWORD i = 0; i < len; i++)
            __asm__ volatile ("outb %0, $0xe9" :: "a"(line[i]));
    if (!WriteFile(log_file, line, len, &done, NULL) || done != len)
        ExitProcess(98);
}

static void fail(int line)
{
    char text[100];
    wsprintfA(text, "LOADFAIL FAIL line=%d error=%lu\r\n", line, GetLastError());
    emit(text);
    ExitProcess(1);
}
#define CHECK(ok) do { if (!(ok)) fail(__LINE__); } while (0)

static void observe(const char *label, int attach, int reject, int detach)
{
    int seen[4] = { 0 };
    for (int i = 0; i < 4; ++i) {
        DWORD rc;
        while ((rc = WaitForSingleObject(counter[i], 0)) == WAIT_OBJECT_0)
            ++seen[i];
        CHECK(rc == WAIT_TIMEOUT);
    }
    char line[128];
    wsprintfA(line, "LOADFAIL %s attach=%d refuse=%d detach=%d wake=%d\r\n",
              label, seen[0], seen[1], seen[2], seen[3]);
    emit(line);
    CHECK(seen[0] == attach && seen[1] == reject);
    /* Record whether SE detaches a refusing entry point without imposing
     * win98rw's rollback convention on the reference. */
    CHECK(seen[2] == detach || (!trace && reject && seen[2] == reject));
    CHECK(seen[3] == (delay ? seen[0] + seen[1] + seen[2] : 0));
}

static void rejected(const char *path, int missing)
{
    CHECK(!visible(path));
    SetLastError(0);
    HMODULE h = LoadLibraryA(path);
    DWORD err = GetLastError();
    char line[100];
    wsprintfA(line, "LOADFAIL %s error=%lu visible=%d\r\n", path, err,
              visible(path) != NULL);
    emit(line);
    CHECK(!h && !visible(path));
    if (missing)
        CHECK(!visible(need));
    observe(missing ? "missing" : "refused", 0, !missing, 0);
    if (trace)
        CHECK(err == (missing ? ERROR_DLL_NOT_FOUND : ERROR_DLL_INIT_FAILED));
}

static void refuse(const char *path)
{
    CHECK(SetEnvironmentVariableA("LF_REFUSE", "1"));
    rejected(path, 0);
    CHECK(SetEnvironmentVariableA("LF_REFUSE", "0"));
}

static int count(HMODULE h)
{
    count_fn fn = (void *)GetProcAddress(h, "LfCount");
    CHECK(fn);
    return fn();
}

static void last(const char *path, HMODULE h)
{
    CHECK(FreeLibrary(h) && !visible(path));
    observe("last", 0, 0, 1);
}

static void child(const char *path)
{
    /* The parent is still using the same DLL in its own process. */
    refuse(path);
    HMODULE h = LoadLibraryA(path);
    CHECK(h && visible(path) == h);
    int got = count(h);
    observe("child retry", 1, 0, 0);
    last(path, h);
    CHECK(LoadLibraryA(path) != NULL);
    /* Leave the second load for process exit. The parent reads both events. */
    CHECK(CloseHandle(log_file));
    ExitProcess(40 + got);
}

static void run_child(int share)
{
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "LOADFAIL.EXE /P";
    if (share)
        cmd[sizeof cmd - 2] = 'S';
    CHECK(CreateProcessA("C:\\LOADFAIL.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    DWORD code;
    CHECK(WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(pi.hProcess, &code));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    char text[90];
    wsprintfA(text, "LOADFAIL %s child_exit=%lu\r\n", share ? "shared" : "private", code);
    emit(text);
    CHECK(code == (share ? 42u : 41u));
    observe("child exit", 1, 0, 1);
}

static void test(const char *path)
{
    const int share = path == shared;
    emit(share ? "LOADFAIL shared\r\n" : path == priv ? "LOADFAIL private\r\n" :
         "LOADFAIL missing import\r\n");
    if (path == bad) {
        CHECK(GetFileAttributesA(need) == INVALID_FILE_ATTRIBUTES);
        CHECK(GetFileAttributesA(bad) != INVALID_FILE_ATTRIBUTES);
        rejected(bad, 1);
        rejected(bad, 1);
        CHECK(CopyFileA("C:\\LFNEED.BIN", need, TRUE));
    } else {
        refuse(path);
        refuse(path);
    }
    HMODULE h = LoadLibraryA(path);
    CHECK(h && count(h) == 1);
    CHECK(LoadLibraryA(path) == h);
    observe("two references", 1, 0, 0);
    CHECK(FreeLibrary(h) && visible(path) == h);
    observe("one reference", 0, 0, 0);
    if (path != bad)
        run_child(share);
    CHECK(visible(path) == h);
    int got = count(h);
    char line[64];
    wsprintfA(line, "LOADFAIL remaining_count=%d\r\n", got);
    emit(line);
    CHECK(got == (share ? 3 : 2));
    last(path, h);
    h = LoadLibraryA(path);
    CHECK(h && count(h) == 1);
    observe("fresh", 1, 0, 0);
    last(path, h);
}

static int flag(const char *name)
{
    char v[4];
    return GetEnvironmentVariableA(name, v, sizeof v) == 1 && v[0] == '1';
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd);
    while (n && (cmd[n-1] == ' ' || cmd[n-1] == '\t'))
        --n;
    int mode = n >= 2 && cmd[n-2] == '/' && (n == 2 || cmd[n-3] == ' ') ? (cmd[n-1] | 32) : 0;
    int worker = mode == 'p' || mode == 's';
    trace = worker ? flag("LF_TRACE") : mode == 't' || mode == 'w';
    delay = worker ? flag("LF_DELAY") : mode == 'w';
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    const char *file = !worker ? "C:\\LOADFAIL.LOG" :
                       mode == 's' ? "C:\\LFSHARE.LOG" : "C:\\LFPRIV.LOG";
    log_file = CreateFileA(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, 0, NULL);
    CHECK(log_file != INVALID_HANDLE_VALUE);
    for (int i = 0; i < 4; ++i) {
        counter[i] = worker ? OpenSemaphoreA(SYNCHRONIZE, FALSE, events[i]) :
                              CreateSemaphoreA(NULL, 0, 32, events[i]);
        CHECK(counter[i]);
    }
    if (worker)
        child(mode == 'p' ? priv : shared);
    CHECK(SetEnvironmentVariableA("LF_TRACE", trace ? "1" : "0"));
    CHECK(SetEnvironmentVariableA("LF_DELAY", delay ? "1" : "0"));
    CHECK(SetEnvironmentVariableA("LF_REFUSE", "0"));
    observe("start", 0, 0, 0);
    test(bad);
    test(priv);
    test(shared);
    for (int i = 0; i < 4; ++i)
        CloseHandle(counter[i]);
    emit("LOADFAIL PASS\r\n");
    CloseHandle(log_file);
    ExitProcess(0);
}
