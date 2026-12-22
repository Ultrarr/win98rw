/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDTEST.EXE on a disposable boot. Each child opens its own copy of
 * controlled.asm. Only the parent can post either semaphore. */
#include <windows.h>

enum { LIMIT_MS = 6500 };
static struct target {
    HANDLE device, ready;
    PROCESS_INFORMATION pi;
} targets[2];
static char ready_name[] = "VDREADY1";
static char child_arg[] = " /VDCHILD1";
static const char user_name[] = "VDUSER";
static HANDLE user;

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
    field("VD FAIL line=", line);
    note("\r\n");
    /* Never tear down a live wait on failure. */
    for (;;)
        Sleep(1000);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static void select_child(DWORD i)
{
    child_arg[sizeof child_arg - 2] = '1' + i;
    ready_name[sizeof ready_name - 2] = '1' + i;
}

static HANDLE open_device(DWORD i)
{
    note("O");
    HANDLE h = CreateFileA(i ? "\\\\.\\C:\\EXITVXB.VXD" : "\\\\.\\C:\\EXITVXD.VXD",
                           0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    return h;
}

static void command(HANDLE h, DWORD code)
{
    DWORD n;
    REQUIRE(DeviceIoControl(h, code, NULL, 0, NULL, 0, &n, NULL));
}

static DWORD WINAPI worker(void *arg)
{
    DWORD n, *input = arg;
    DeviceIoControl(targets[input[0] - 1].device, 2, input, 2 * sizeof(DWORD), NULL, 0, &n, NULL);
    note("X");                      /* Neither worker may return here. */
    REQUIRE(SetEvent(user));
    return 1;
}

static void child(DWORD i)
{
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name);
    user = OpenEventA(EVENT_MODIFY_STATE, FALSE, user_name);
    REQUIRE(ready && user);
    targets[i].device = open_device(i);
    command(targets[i].device, 1);
    note("D");
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    HANDLE gate = CreateEventA(NULL, FALSE, FALSE, NULL);
    REQUIRE(open_event && gate);
    DWORD input[2] = { i + 1, open_event(gate) }, tid;
    REQUIRE(input[1]);
    HANDLE thread = CreateThread(NULL, 0, worker, input, CREATE_SUSPENDED, &tid);
    REQUIRE(thread && SetThreadPriority(thread, THREAD_PRIORITY_HIGHEST));
    REQUIRE(GetThreadPriority(thread) == THREAD_PRIORITY_HIGHEST);
    REQUIRE(ResumeThread(thread) == 1);
    REQUIRE(WaitForSingleObject(gate, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    note("!");
    REQUIRE(SetEvent(ready));
    for (;;)
        Sleep(30000);
}

static HANDLE new_event(const char *name)
{
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, name);
    REQUIRE(h && GetLastError() != ERROR_ALREADY_EXISTS);
    return h;
}

static void launch(DWORD i)
{
    struct target *t = &targets[i];
    char path[MAX_PATH], cmd[MAX_PATH + sizeof child_arg + 2];
    DWORD len = GetModuleFileNameA(NULL, path, sizeof path);
    REQUIRE(len && len < sizeof path);
    select_child(i);
    cmd[0] = '"';
    for (DWORD j = 0; j < len; j++)
        cmd[1 + j] = path[j];
    cmd[1 + len] = '"';
    for (DWORD j = 0; j < sizeof child_arg; j++)
        cmd[2 + len + j] = child_arg[j];
    STARTUPINFOA si = {0};
    si.cb = sizeof si;
    t->ready = new_event(ready_name);
    t->device = open_device(i);
    note("Y");
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &t->pi));
    REQUIRE(WaitForSingleObject(t->ready, 2 * LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(user, 0) == WAIT_TIMEOUT);
}

static void observe(DWORD i, const char *label, DWORD timeout)
{
    HANDLE h = targets[i].pi.hProcess;
    DWORD state = WaitForSingleObject(h, timeout), code = (DWORD)-1;
    BOOL ok = GetExitCodeProcess(h, &code);
    field(label, state);
    field(" code=", code);
    REQUIRE(ok && code == 77 + i && state == (timeout ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
    REQUIRE(WaitForSingleObject(user, 0) == WAIT_TIMEOUT);
}

static void release(DWORD i)
{
    struct target *t = &targets[i];
    command(t->device, 3);
    observe(i, i ? " final2=" : " final1=", LIMIT_MS);
    field("L", i + 1);
    REQUIRE(CloseHandle(t->device));
    note("K");
    REQUIRE(CloseHandle(t->pi.hThread) && CloseHandle(t->pi.hProcess) && CloseHandle(t->ready));
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD n = lstrlenA(cmd), suffix = sizeof child_arg - 1;
    for (DWORD i = 0; i < 2; i++) {
        select_child(i);
        if (n >= suffix && !lstrcmpiA(cmd + n - suffix, child_arg))
            child(i);
    }
    note("VD ");
    /* One latched event catches any user-mode return from either child. */
    user = new_event(user_name);
    launch(0);
    launch(1);
    for (DWORD i = 0; i < 2; i++) {
        field("Z", i + 1);
        BOOL ok = TerminateProcess(targets[i].pi.hProcess, 77 + i);
        field(" term=", !!ok);
        REQUIRE(ok);
    }
    observe(0, " wait1=", 0);
    observe(1, " wait2=", 0);
    release(1);
    observe(0, " mid1=", 0);
#ifdef VD_LOST
    DWORD start_ms = GetTickCount();
    while (GetTickCount() - start_ms <= 31500) {
        REQUIRE(WaitForSingleObject(targets[0].pi.hProcess, 500) == WAIT_TIMEOUT);
        REQUIRE(WaitForSingleObject(user, 0) == WAIT_TIMEOUT);
    }
    observe(0, " late1=", 0);
    field(" ms=", GetTickCount() - start_ms);
    note("\r\nVD HELD\r\n");
    for (;;)
        Sleep(30000);
#else
    release(0);
    REQUIRE(CloseHandle(user));
    note("\r\nVD DONE\r\n");
    ExitProcess(0);
#endif
}
