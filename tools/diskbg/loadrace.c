/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03b. Build as LOADRACE.EXE with LOADTEST's flags. Install it with
 * LOADTEST.EXE, LOADPEER.DLL and WAITDLL.DLL in C:\ on a fresh guest.
 * The ordinary run uses the same public calls on win98rw and 98 SE.
 * /G needs a private H14_GATE hook that drops the loader lock before
 * opening WAITDLL and repeats the lookup after taking the lock again.
 * E9 records use LOAD14 in both runs. Require both cases and PASS. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define TARGET "C:\\WAITDLL.DLL"
#define LIMIT 12000
#include "loadlink.h"

static HANDLE stage, ready, busy, resume, armed;
static HMODULE second;
static int drop;

static void tell(const char *s)
{
    while (*s) __asm__ volatile ("outb %0,$0xe9" :: "a"(*s++));
}

static void require(int ok, DWORD line)
{
    if (!ok) {
        char s[96];
        wsprintfA(s, "LOAD14 FAIL line=%lu error=%lu\r\n", line, GetLastError());
        tell(s);
        ExitProcess(1);
    }
}
#define CHECK(c) require(!!(c), __LINE__)

static DWORD WINAPI contender(void *arg)
{
    (void)arg;
    CHECK(SetEvent(armed) && signaled(stage));
    CHECK(!GetModuleHandleA("WAITDLL.DLL") && WaitForSingleObject(resume, 0) == WAIT_TIMEOUT);
    second = LoadLibraryA(TARGET);
    CHECK(linked(second) && GetModuleHandleA("WAITDLL.DLL") == second);
    if (drop) {
        CHECK(FreeLibrary(second) && !GetModuleHandleA("WAITDLL.DLL"));
        second = NULL;
    }
    /* Only now may the independent process load and release LOADPEER. */
    CHECK(SetEvent(busy));
    return 42;
}

static void token(char *s, DWORD value)
{
    for (int i = 7; i >= 0; i--) {
        s[i] = "0123456789ABCDEF"[value & 15];
        value >>= 4;
    }
}

static void once(int gated)
{
    STARTUPINFOA si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    char cmd[] = "C:\\LOADTEST.EXE /P";
    DWORD result;
    CHECK(ResetEvent(ready) && ResetEvent(stage) && ResetEvent(armed) &&
          ResetEvent(busy) && ResetEvent(resume) && !GetModuleHandleA("WAITDLL.DLL"));
    CHECK(CreateProcessA("C:\\LOADTEST.EXE", cmd, NULL, NULL, FALSE, 0, NULL, "C:\\", &si, &pi));
    CHECK(signaled(ready));
    HANDLE thread = CreateThread(NULL, 0, contender, NULL, 0, NULL);
    CHECK(thread && signaled(armed));
    tell(drop ? "LOAD14 drop begin\r\n" : "LOAD14 keep begin\r\n");
    if (gated) {
        char s[26];
        s[0] = drop ? 'D' : 'K';
        token(s+1, GetCurrentThreadId());
        token(s+9, (DWORD)(UINT_PTR)stage);
        token(s+17, (DWORD)(UINT_PTR)resume);
        s[25] = 0;
        CHECK(SetEnvironmentVariableA("H14_GATE", s));
    } else {
        /* SE/stock control places the same barrier just outside the API. */
        CHECK(SetEvent(stage) && signaled(resume));
    }
    HMODULE first = LoadLibraryA(TARGET);
    CHECK(WaitForSingleObject(stage, 0) == WAIT_OBJECT_0 &&
          WaitForSingleObject(busy, 0) == WAIT_OBJECT_0 &&
          WaitForSingleObject(resume, 0) == WAIT_OBJECT_0);
    CHECK(signaled(thread) && GetExitCodeThread(thread, &result) && result == 42);
    CHECK(signaled(pi.hProcess) && GetExitCodeProcess(pi.hProcess, &result) && !result);
    CHECK(CloseHandle(thread) && CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
    CHECK(SetEnvironmentVariableA("H14_GATE", "0"));
    CHECK(linked(first) && GetModuleHandleA("WAITDLL.DLL") == first);
    CHECK(drop ? second == NULL : first == second);
    CHECK(FreeLibrary(first));
    if (!drop) {
        CHECK(GetModuleHandleA("WAITDLL.DLL") == second && linked(second));
        CHECK(FreeLibrary(second));
    }
    CHECK(!GetModuleHandleA("WAITDLL.DLL"));
    HMODULE fresh = LoadLibraryA(TARGET);
    CHECK(linked(fresh) && FreeLibrary(fresh) && !GetModuleHandleA("WAITDLL.DLL"));
    tell(drop ? "LOAD14 drop peer=0 imports=5 fresh=1 remaining=0\r\n" :
                "LOAD14 keep peer=0 imports=5 fresh=1 remaining=0\r\n");
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd);
    int gated = n >= 3 && cmd[n-3] == ' ' && cmd[n-2] == '/' && (cmd[n-1] | 32) == 'g';
    CHECK(SetEnvironmentVariableA("WAIT_HOLD", "0") && SetEnvironmentVariableA("H14_GATE", "0"));
    stage = CreateEventA(NULL, TRUE, FALSE, NULL);
    armed = CreateEventA(NULL, TRUE, FALSE, NULL);
    ready = CreateEventA(NULL, TRUE, FALSE, "H03Ready");
    busy = CreateEventA(NULL, TRUE, FALSE, "H03Busy");
    resume = CreateEventA(NULL, TRUE, FALSE, "H03Resume");
    CHECK(stage && armed && ready && busy && resume);
    tell(gated ? "LOAD14 internal\r\n" : "LOAD14 external\r\n");
    drop = 0;
    once(gated);
    drop = 1;
    once(gated);
    CHECK(CloseHandle(stage) && CloseHandle(armed) && CloseHandle(ready) &&
          CloseHandle(busy) && CloseHandle(resume));
    tell("LOAD14 PASS\r\n");
    ExitProcess(0);
}
