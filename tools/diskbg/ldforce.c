/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private disposable H03b guest. Observe only our test DLL and own worker. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define TARGET "C:\\LDGATE.DLL"
#define NAME "LDGATE.DLL"
#define ENTER "H03O9Enter"
#define OK "H03O9Return"
#define STOP "H03O9Stop"
#define LIMIT 12000

#ifdef H03_GATE_DLL
static BOOL notify(const char *name)
{
    HANDLE e = OpenEventA(EVENT_MODIFY_STATE, FALSE, name);
    if (!e) return FALSE;
    BOOL signalled = SetEvent(e);
    CloseHandle(e);
    return signalled;
}

BOOL WINAPI entry(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)self;
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    char mode[4];
    if (GetEnvironmentVariableA("H03_OWNER", mode, sizeof mode) != 1)
        return FALSE;
    if (mode[0] == '1') {
        HANDLE stop = OpenEventA(SYNCHRONIZE, FALSE, STOP);
        if (!stop) return FALSE;
        BOOL resumed = notify(ENTER) && WaitForSingleObject(stop, LIMIT) == WAIT_OBJECT_0;
        CloseHandle(stop);
        if (!resumed) return FALSE;
    } else if (mode[0] != '0' || !notify(ENTER)) {
        return FALSE;
    }
    /* Indicates the TRUE branch. Only a subsequent successful LoadLibrary
     * return confirms the caller got control back with a reference. */
    return notify(OK);
}
#else
static HANDLE entered, success, observe, logfile;

static void log_line(const char *s)
{
    DWORD n = lstrlenA(s), done;
    if (!WriteFile(logfile, s, n, &done, NULL) || done != n) ExitProcess(2);
}

static void check(int ok, DWORD line)
{
    if (!ok) {
        char text[80];
        wsprintfA(text, "OWNER9 FAIL line=%lu err=%lu\r\n", line, GetLastError());
        log_line(text);
        ExitProcess(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)

static int signalled(HANDLE e)
{
    DWORD result = WaitForSingleObject(e, 0);
    CHECK(result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT);
    return result == WAIT_OBJECT_0;
}

static HANDLE new_event(const char *name)
{
    SetLastError(0);
    HANDLE e = CreateEventA(NULL, TRUE, FALSE, name);
    CHECK(e && GetLastError() != ERROR_ALREADY_EXISTS && !signalled(e));
    return e;
}

static DWORD WINAPI owner(void *arg)
{
    (void)arg;
    LoadLibraryA(TARGET);
    return 41;  /* Unexpected timeout or early completion. */
}

static void probe(int fresh)
{
    char s[140];
    CHECK(!signalled(entered) && !signalled(success));
    HMODULE old = GetModuleHandleA(NAME);
    wsprintfA(s, "OWNER9 %s visible=%u enter=0 ok=0\r\n", fresh ? "fresh" : "retry", !!old);
    log_line(s);
    SetLastError(0);
    HMODULE h = LoadLibraryA(TARGET);
    DWORD err = h ? 0 : GetLastError();
    int called = signalled(entered), ok = signalled(success);
    wsprintfA(s, "OWNER9 load=%u same=%u error=%lu enter=%u ok=%u\r\n",
              !!h, !!h && h == old, err, called, ok);
    log_line(s);
    /* Never invoke exports, including on a successful retry. Release only
     * the reference acquired above. Do not drain the owner's reference. */
    if (h) CHECK(FreeLibrary(h));
    int left = !!GetModuleHandleA(NAME);
    wsprintfA(s, "OWNER9 released=%u remaining=%u\r\n", !!h, left);
    log_line(s);
    if (fresh) CHECK(!old && h && called && ok && !left);
}

static DWORD WINAPI peer(void *arg)
{
    (void)arg;
    CHECK(WaitForSingleObject(observe, LIMIT) == WAIT_OBJECT_0);
    probe(0);
    return 42;
}

static void forced(void)
{
    HANDLE stop = new_event(STOP);
    CHECK(SetEnvironmentVariableA("H03_OWNER", "1"));
    observe = new_event(NULL);
    HANDLE other = CreateThread(NULL, 0, peer, NULL, 0, NULL);
    CHECK(other);
    HANDLE t = CreateThread(NULL, 0, owner, NULL, 0, NULL);
    CHECK(t && WaitForSingleObject(entered, LIMIT) == WAIT_OBJECT_0);
    CHECK(!signalled(t) && !signalled(success));
    CHECK(TerminateThread(t, 55));
    DWORD code;
    CHECK(WaitForSingleObject(t, LIMIT) == WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(t, &code) && code == 55);
    CHECK(signalled(entered) && !signalled(success));
    log_line("OWNER9 owner exit=55 enter=1 ok=0\r\n");
    CHECK(ResetEvent(entered));
    CHECK(SetEnvironmentVariableA("H03_OWNER", "0"));
    CHECK(SetEvent(observe));
    DWORD state = WaitForSingleObject(other, 4000);
    if (state == WAIT_TIMEOUT) {
        log_line("OWNER9 timeout\r\n");
        CloseHandle(logfile);
        ExitProcess(3);
    }
    CHECK(state == WAIT_OBJECT_0 && GetExitCodeThread(other, &code) && code == 42);
    CHECK(CloseHandle(t) && CloseHandle(other) && CloseHandle(observe) && CloseHandle(stop));
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd);
    if (n < 3 || cmd[n-3] != ' ' || cmd[n-2] != '/') ExitProcess(4);
    int fresh = cmd[n-1] == 'C';
    if (!fresh && cmd[n-1] != 'F') ExitProcess(4);
    logfile = CreateFileA(fresh ? "C:\\O9CLEAN.LOG" : "C:\\O9STOP.LOG",
                          GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (logfile == INVALID_HANDLE_VALUE) ExitProcess(2);
    CHECK(!GetModuleHandleA(NAME));
    entered = new_event(ENTER);
    success = new_event(OK);
    if (fresh) {
        CHECK(SetEnvironmentVariableA("H03_OWNER", "0"));
        probe(1);
    } else {
        forced();
    }
    CHECK(CloseHandle(entered) && CloseHandle(success));
    log_line("OWNER9 done\r\n");
    CloseHandle(logfile);
    ExitProcess(0);
}
#endif
