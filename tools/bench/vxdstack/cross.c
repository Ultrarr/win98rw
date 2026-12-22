/* SPDX-License-Identifier: GPL-2.0-or-later
 * VXTEST and LIFEVXD on a disposable boot. Exercise a second open
 * across close, then repeat after a forced exit with a live wait. */
#include <windows.h>

enum { LIMIT_MS = 6500 };
static const char child_arg[] = " /VXCHILD";
static const char ready_name[] = "VXREADY";
static DWORD input[2];
static int live;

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
    if (ok)
        return;
    field("VX FAIL line=", line);
    note("\r\n");
    /* Leave any outstanding callback resident until the host stops us. */
    while (live)
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static HANDLE open_device(void)
{
    HANDLE h = CreateFileA("\\\\.\\C:\\LIFEVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE)
        field(" open_error=", GetLastError());
    REQUIRE(h != INVALID_HANDLE_VALUE);
    return h;
}

static void close_device(HANDLE h)
{
    note("L");
    REQUIRE(CloseHandle(h));
    note("K");
}

static BOOL command(HANDLE h, DWORD code)
{
    DWORD n;
    return DeviceIoControl(h, code, NULL, 0, NULL, 0, &n, NULL);
}

static DWORD WINAPI worker(void *arg)
{
    DWORD n;
    BOOL ok = DeviceIoControl(arg, 2, input, sizeof input, NULL, 0, &n, NULL);
    note("X");
    return !!ok;
}

static void run(DWORD round)
{
    HANDLE second = NULL, third = NULL, ready = NULL;
    if (round == 2) {
        ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name);
        REQUIRE(ready);
    } else {
        field("VX r=", round);
        note(" ");
    }
    note("O");
    HANDLE first = open_device();
    if (round != 2) {
        note("Q");
        second = open_device();
        REQUIRE(first != second);
        note("q");
        if (round == 3) {
            note("H");
            third = open_device();
            REQUIRE(first != third && second != third);
            note("h");
        }
    }
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    HANDLE gate = CreateEventA(NULL, FALSE, FALSE, NULL);
    REQUIRE(gate && open_event);
    input[0] = 1;
    input[1] = open_event(gate);
    REQUIRE(input[1] && command(first, 1));
    live = 1;
    note("D");
    DWORD tid;
    HANDLE thread = CreateThread(NULL, 0, worker, third ? second : first, CREATE_SUSPENDED, &tid);
    REQUIRE(thread && SetThreadPriority(thread, THREAD_PRIORITY_HIGHEST));
    REQUIRE(GetThreadPriority(thread) == THREAD_PRIORITY_HIGHEST);
    REQUIRE(ResumeThread(thread) == 1);
    REQUIRE(WaitForSingleObject(gate, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    if (round == 2) {
        REQUIRE(command(first, 8));
        note("S!");
        REQUIRE(SetEvent(ready));
        for (;;)
            Sleep(30000);
    }
    close_device(first);
    note("[");
    HANDLE sender = third ? third : second;
    BOOL ok = command(sender, 9);
    note("]");
    REQUIRE(ok && WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    ok = command(sender, 3);
    note("M");
    REQUIRE(ok && WaitForSingleObject(thread, LIMIT_MS) == WAIT_OBJECT_0);
    note("J");
    DWORD result;
    REQUIRE(GetExitCodeThread(thread, &result));
    note("F");
    REQUIRE(command(sender, 5));
    close_device(second);
    if (third)
        close_device(third);
    live = 0;
    field(" exit=", result);
    note("\r\n");
    REQUIRE(result == 1 && CloseHandle(thread) && CloseHandle(gate));
}

static void child_round(void)
{
    char path[MAX_PATH], cmd[MAX_PATH + sizeof child_arg + 2];
    DWORD len = GetModuleFileNameA(NULL, path, sizeof path);
    REQUIRE(len && len < sizeof path);
    cmd[0] = '"';
    for (DWORD i = 0; i < len; i++)
        cmd[1 + i] = path[i];
    cmd[1 + len] = '"';
    for (DWORD i = 0; i < sizeof child_arg; i++)
        cmd[2 + len + i] = child_arg[i];
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    si.cb = sizeof si;
    note("VX r=2 P");
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, ready_name);
    REQUIRE(ready && GetLastError() != ERROR_ALREADY_EXISTS);
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    REQUIRE(WaitForSingleObject(ready, 2 * LIMIT_MS) == WAIT_OBJECT_0);
    note("Z");
    BOOL ok = TerminateProcess(pi.hProcess, 77);
    DWORD error = ok ? 0 : GetLastError();
    DWORD state = WaitForSingleObject(pi.hProcess, 0), code = (DWORD)-1;
    BOOL got = GetExitCodeProcess(pi.hProcess, &code);
    field(" term=", !!ok);
    if (!ok)
        field(" error=", error);
    field(" wait=", state);
    field(" code=", code);
    /* Keep the evidence even when termination failed or was deferred. */
    Sleep(1000);
    DWORD final = WaitForSingleObject(pi.hProcess, 0), result = (DWORD)-1;
    BOOL done = GetExitCodeProcess(pi.hProcess, &result);
    field(" final=", final);
    field(" code=", result);
    note("\r\n");
    REQUIRE(ok && got && (state == WAIT_TIMEOUT || state == WAIT_OBJECT_0));
    REQUIRE(final == WAIT_OBJECT_0 && done && result == 77);
    REQUIRE(CloseHandle(pi.hThread) && CloseHandle(pi.hProcess) && CloseHandle(ready));
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD n = lstrlenA(cmd), suffix = sizeof child_arg - 1;
    if (n >= suffix && !lstrcmpiA(cmd + n - suffix, child_arg))
        run(2);
    run(1);
    child_round();
    run(3);
    note("VX DONE\r\n");
    ExitProcess(0);
}
