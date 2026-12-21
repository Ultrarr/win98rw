/* SPDX-License-Identifier: GPL-2.0-or-later
 * VCTEST.EXE, standalone CreateProcess primary-thread handle probe.
 * The first hThread stays open across a second child launch. */
#include <windows.h>

enum { LIMIT = 6500, FIRST = 37, SECOND = 58 };
static char child_arg[] = " /PRIMARY1";
static char ready_name[] = "VCPREADY1";
static char gate_name[] = "VCPGATE1";

static void note(const char *s)
{
    for (; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static void field(const char *s, DWORD value)
{
    char buf[11], *p = buf + sizeof buf;
    *--p = 0;
    do {
        *--p = '0' + value % 10;
    } while ((value /= 10));
    note(s);
    note(p);
}

static void check(int ok, DWORD line)
{
    if (!ok) {
        field("VC FAIL line=", line);
        note("\r\n");
        ExitProcess(1);
    }
}
#define REQUIRE(x) check(!!(x), __LINE__)

static void select_child(DWORD n)
{
    child_arg[sizeof child_arg - 2] = '0' + n;
    ready_name[sizeof ready_name - 2] = '0' + n;
    gate_name[sizeof gate_name - 2] = '0' + n;
}

static HANDLE new_event(const char *name)
{
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, name);
    REQUIRE(h && GetLastError() != ERROR_ALREADY_EXISTS);
    return h;
}

/* Confirm the reported TID against the live child, without assuming any
 * relationship between a process ID and a thread ID. */
static const char *tid_name(DWORD tid)
{
    static char name[] = "VCPTID00000000";
    for (DWORD i = 0; i < 8; ++i, tid >>= 4)
        name[sizeof name - 2 - i] = "0123456789ABCDEF"[tid & 15];
    return name;
}

static void child(DWORD n)
{
    HANDLE gate = OpenEventA(SYNCHRONIZE, FALSE, gate_name);
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name);
    HANDLE identity = new_event(tid_name(GetCurrentThreadId()));
    REQUIRE(gate && ready && SetEvent(ready));
    /* Stay runnable while the parent suspends this thread. */
    DWORD start_ms = GetTickCount(), state;
    while ((state = WaitForSingleObject(gate, 0)) == WAIT_TIMEOUT)
        REQUIRE(GetTickCount() - start_ms < LIMIT);
    REQUIRE(state == WAIT_OBJECT_0);
    REQUIRE(SetEvent(ready));           /* acknowledge the gate after resume */
    REQUIRE(CloseHandle(identity) && CloseHandle(ready) && CloseHandle(gate));
    if (n == 1) ExitThread(FIRST);
    ExitProcess(SECOND);
}

static DWORD thread_state(HANDLE thread, int live)
{
    DWORD code;
    REQUIRE(WaitForSingleObject(thread, 0) == (live ? WAIT_TIMEOUT : WAIT_OBJECT_0));
    if (!GetExitCodeThread(thread, &code)) {
        field(" error=", GetLastError());
        REQUIRE(0);
    }
    REQUIRE(live ? code == STILL_ACTIVE : code != STILL_ACTIVE);
    return code;
}

static HANDLE run(DWORD n, HANDLE old, DWORD *previous, DWORD *result)
{
    select_child(n);
    HANDLE ready = new_event(ready_name), gate = new_event(gate_name);
    char path[MAX_PATH], cmd[MAX_PATH + sizeof child_arg + 2];
    DWORD len = GetModuleFileNameA(NULL, path, sizeof path);
    REQUIRE(len && len < sizeof path);
    cmd[0] = '"';
    for (DWORD i = 0; i < len; ++i)
        cmd[1 + i] = path[i];
    cmd[1 + len] = '"';
    for (DWORD i = 0; i < sizeof child_arg; ++i)
        cmd[2 + len + i] = child_arg[i];
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    si.cb = sizeof si;
    field("VC primary=", n);
    note(" Y");
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    REQUIRE(pi.hThread && pi.hThread != INVALID_HANDLE_VALUE && pi.hThread != old);
    REQUIRE(pi.hProcess && pi.hProcess != pi.hThread && pi.dwThreadId);
    REQUIRE(WaitForSingleObject(ready, LIMIT) == WAIT_OBJECT_0);
    HANDLE identity = OpenEventA(SYNCHRONIZE, FALSE, tid_name(pi.dwThreadId));
    REQUIRE(identity && CloseHandle(identity));
    note("T");
    thread_state(pi.hThread, 1);
    REQUIRE(ResetEvent(ready));
    if (old) {
        REQUIRE(thread_state(old, 0) == *previous);
        field(" old=", *previous);
    }
    DWORD before = SuspendThread(pi.hThread);
    field(" suspend=", before);
    REQUIRE(before == 0);
    REQUIRE(SetEvent(gate));
    DWORD poll = WaitForSingleObject(ready, 200);
    field(" wait=", poll);
    REQUIRE(poll == WAIT_TIMEOUT);
    thread_state(pi.hThread, 1);
    REQUIRE(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
    DWORD prior = ResumeThread(pi.hThread);
    field(" resume=", prior);
    REQUIRE(prior == 1);
    REQUIRE(WaitForSingleObject(ready, LIMIT) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(pi.hProcess, LIMIT) == WAIT_OBJECT_0);
    DWORD code, expected = n == 1 ? FIRST : SECOND;
    REQUIRE(GetExitCodeProcess(pi.hProcess, &code) && code == expected);
    field(" process=", code);
    REQUIRE(CloseHandle(pi.hProcess));
    REQUIRE(WaitForSingleObject(pi.hThread, LIMIT) == WAIT_OBJECT_0);
    *result = thread_state(pi.hThread, 0);
    field(" thread=", *result);
    REQUIRE(CloseHandle(ready) && CloseHandle(gate));
    note("\r\n");
    return pi.hThread;
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD len = lstrlenA(cmd), suffix = sizeof child_arg - 1;
    for (DWORD n = 1; n <= 2; ++n) {
        select_child(n);
        if (len >= suffix && !lstrcmpiA(cmd + len - suffix, child_arg))
            child(n);
    }
    DWORD first, second;
    HANDLE old = run(1, NULL, NULL, &first);
    HANDLE fresh = run(2, old, &first, &second);
    REQUIRE(thread_state(old, 0) == first);
    REQUIRE(CloseHandle(old));
    REQUIRE(thread_state(fresh, 0) == second);
    REQUIRE(CloseHandle(fresh));
    note("VC DONE\r\n");
    ExitProcess(0);
}
