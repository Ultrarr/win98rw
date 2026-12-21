/* SPDX-License-Identifier: GPL-2.0-or-later
 * LIFEVXD on a disposable boot. A controller and a waiter share the
 * only open device handle. The process-exit round runs in a child. */
#include <windows.h>

enum { LIMIT_MS = 6500 };
static HANDLE device;
static DWORD input[2];
static int live;
static const char child_arg[] = " /VLCHILD";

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
    field("VL FAIL line=", line);
    note("\r\n");
    /* Leave a pending callback resident until the host ends the boot. */
    while (live)
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static BOOL command(DWORD code)
{
    DWORD n;
    return DeviceIoControl(device, code, NULL, 0, NULL, 0, &n, NULL);
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    DWORD n;
    BOOL ok = DeviceIoControl(device, 2, input, sizeof input, NULL, 0, &n, NULL);
    note("X");
    return !!ok;
}

static void signal_one(void)
{
    BOOL ok = command(3);
    note("M");
    REQUIRE(ok);
}

static void spin(void)
{
    DWORD start = GetTickCount();
    do {
        DWORD cycles = 65536;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(cycles) :: "cc");
    } while ((LONG)(GetTickCount() - start) < 1000);
}

static void close_device(void)
{
    note("L");
    BOOL ok = CloseHandle(device);
    if (!ok)
        field(" close_error=", GetLastError());
    REQUIRE(ok);
    note("K");
}

static void run(DWORD round)
{
    if (round != 6) {
        field("VL r=", round);
        note(" ");
    }
    note("O");
    device = CreateFileA("\\\\.\\C:\\LIFEVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                         FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(device != INVALID_HANDLE_VALUE);
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    HANDLE gate = CreateEventA(NULL, FALSE, FALSE, NULL);
    REQUIRE(gate && open_event);
    input[0] = 1;
    input[1] = open_event(gate);
    REQUIRE(input[1] && command(1));
    live = 1;
    note("D");
    DWORD tid, irq_error = 0;
    int level = round == 2 ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_HIGHEST;
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, CREATE_SUSPENDED, &tid);
    REQUIRE(thread && SetThreadPriority(thread, level) && GetThreadPriority(thread) == level);
    REQUIRE(ResumeThread(thread) == 1);
    REQUIRE(WaitForSingleObject(gate, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);

    if (round == 3 || round == 4) {
        BOOL ok = command(round + 3);
        if (!ok)
            irq_error = GetLastError();
        spin();
        if (!ok) {
            if (irq_error != ERROR_NOT_SUPPORTED)
                field(" irq_error=", irq_error);
            REQUIRE(irq_error == ERROR_NOT_SUPPORTED);
            signal_one();
        }
    } else if (round == 5 || round == 6) {
        REQUIRE(command(8));
        note("S");
        if (round == 6) {
            note("E");
            ExitProcess(42);
        }
        close_device();
        spin();
    } else {
        signal_one();
    }

    DWORD result;
    REQUIRE(WaitForSingleObject(thread, LIMIT_MS) == WAIT_OBJECT_0);
    note("J");
    REQUIRE(GetExitCodeThread(thread, &result));
    if (round != 5) {
        note("F");
        REQUIRE(command(5));
        close_device();
    }
    live = 0;
    field(" exit=", result);
    if (round == 3 || round == 4)
        field(" irq=", irq_error);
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
    note("VL r=6 P");
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    REQUIRE(WaitForSingleObject(pi.hProcess, 2 * LIMIT_MS) == WAIT_OBJECT_0);
    DWORD result;
    REQUIRE(GetExitCodeProcess(pi.hProcess, &result));
    field(" child=", result);
    note("\r\n");
    REQUIRE(result == 42 && CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
    /* Allow an outstanding 400 ms callback to run before the next open. */
    Sleep(1000);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD n = lstrlenA(cmd), suffix = sizeof child_arg - 1;
    if (n >= suffix && !lstrcmpiA(cmd + n - suffix, child_arg)) {
        run(6);
        ExitProcess(1);
    }
    for (DWORD i = 1; i <= 5; i++)
        run(i);
    child_round();
    run(7);
    note("VL DONE\r\n");
    ExitProcess(0);
}
