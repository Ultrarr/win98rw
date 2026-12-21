/* SPDX-License-Identifier: GPL-2.0-or-later
 * VCTEST and EXITVXD on a disposable boot. Only the parent can release
 * the child's VxD waits. No timer is allowed to post a semaphore. */
#include <windows.h>

enum { LIMIT_MS = 6500 };
#if defined(VC_SUSPEND)
enum { FIRST = 7, LAST = 8 };
#elif defined(VC_LATE)
enum { FIRST = 6, LAST = 6 };
#else
enum { FIRST = 1, LAST = 5 };
#endif
static char child_arg[] = " /VCCHILD1";
static char ready_name[] = "VCREADY1";
static char user_name[] = "VCUSER1";
static HANDLE device, user;
static DWORD input[3][2];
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
    field("VC FAIL line=", line);
    note("\r\n");
    /* Avoid unloading a driver with a pending callback or live wait. */
    while (live)
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static void select_round(DWORD round)
{
    child_arg[sizeof child_arg - 2] = '0' + round;
    ready_name[sizeof ready_name - 2] = '0' + round;
    user_name[sizeof user_name - 2] = '0' + round;
}

static void open_device(void)
{
    note("O");
    device = CreateFileA("\\\\.\\C:\\EXITVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                         FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (device == INVALID_HANDLE_VALUE)
        field(" open_error=", GetLastError());
    REQUIRE(device != INVALID_HANDLE_VALUE);
    live = 1;
}

static void command(DWORD code)
{
    DWORD n;
    REQUIRE(DeviceIoControl(device, code, NULL, 0, NULL, 0, &n, NULL));
}

static DWORD WINAPI worker(void *arg)
{
    DWORD n;
    BOOL ok = DeviceIoControl(device, 2, arg, sizeof input[0], NULL, 0, &n, NULL);
    note("X");
    REQUIRE(ok && SetEvent(user));
    return 1;
}

static void child(DWORD round)
{
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name);
    user = OpenEventA(EVENT_MODIFY_STATE, FALSE, user_name);
    REQUIRE(ready && user);
    open_device();
    command(1);
    note("D");
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(open_event);
    DWORD count = round == 3 || round == 4 ? 3 : 1;
    for (DWORD i = 0; i < count; i++) {
        HANDLE gate = CreateEventA(NULL, FALSE, FALSE, NULL);
        REQUIRE(gate);
        input[i][0] = i + 1;
        input[i][1] = open_event(gate);
        REQUIRE(input[i][1]);
        DWORD tid;
        HANDLE thread = CreateThread(NULL, 0, worker, input[i], CREATE_SUSPENDED, &tid);
        REQUIRE(thread && SetThreadPriority(thread, THREAD_PRIORITY_HIGHEST));
        REQUIRE(GetThreadPriority(thread) == THREAD_PRIORITY_HIGHEST);
        REQUIRE(ResumeThread(thread) == 1);
        REQUIRE(WaitForSingleObject(gate, LIMIT_MS) == WAIT_OBJECT_0);
        REQUIRE(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    }
    note("!");
    REQUIRE(SetEvent(ready));
    if (round == 5 || round == 8) {
        /* No KERNEL32 call, yield or timer in the target from here on. */
        note("A");
        for (;;)
            __asm__ volatile ("nop");
    }
    for (;;)
        Sleep(30000);
}

static void observe(HANDLE process, const char *label, DWORD timeout)
{
    DWORD state = WaitForSingleObject(process, timeout), code = (DWORD)-1;
    BOOL ok = GetExitCodeProcess(process, &code);
    field(label, state);
    field(" code=", code);
    REQUIRE(ok && code == 77 && state == (timeout ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
}

static HANDLE new_event(const char *name)
{
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, name);
    REQUIRE(h && GetLastError() != ERROR_ALREADY_EXISTS);
    return h;
}

static void run(DWORD round)
{
    select_round(round);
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
    field("VC r=", round);
    note(" ");
    HANDLE ready = new_event(ready_name);
    user = new_event(user_name);
    open_device();
    note("Y");
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    REQUIRE(WaitForSingleObject(ready, 2 * LIMIT_MS) == WAIT_OBJECT_0);
    if (round == 5 || round >= 7)
        Sleep(round == 5 ? 100 : 150);               /* let the child leave SetEvent */
    REQUIRE(WaitForSingleObject(user, 0) == WAIT_TIMEOUT);
    if (round == 1 || round == 4) {
        command(3);
        REQUIRE(WaitForSingleObject(user, LIMIT_MS) == WAIT_OBJECT_0);
        /* In the mixed round only the first worker may return to user
         * code. Keep the event armed for either subsequent return. */
        if (round == 4)
            REQUIRE(ResetEvent(user));
    }
    if (round >= 7) {
        /* Only suspend the primary thread. The worker stays in the
         * VxD. No ResumeThread is allowed to complete this exit. */
        DWORD count = SuspendThread(pi.hThread);
        field(" suspend=", count);
        REQUIRE(count == 0);
    }
    note("Z");
    BOOL ok = TerminateProcess(pi.hProcess, 77);
    DWORD error = ok ? 0 : GetLastError();
    field(" term=", !!ok);
    if (!ok)
        field(" error=", error);
    REQUIRE(ok);
    if (round != 1) {
        observe(pi.hProcess, " wait=", 0);
        if (round == 6) {
            /* Drop the signalling handle with the wait still live.
             * The child's open must keep the same driver and semaphore.
             * Withhold the only post past the synchronous VMM timeout. */
            DWORD start = GetTickCount();
            note("L");
            REQUIRE(CloseHandle(device));
            open_device();
            note("K");
            while (GetTickCount() - start < 31500) {
                REQUIRE(WaitForSingleObject(pi.hProcess, 500) == WAIT_TIMEOUT);
                REQUIRE(WaitForSingleObject(user, 0) == WAIT_TIMEOUT);
            }
            observe(pi.hProcess, " late=", 0);
            field(" ms=", GetTickCount() - start);
        }
        if (round == 3 || round == 4) {
            if (round == 3) {
                command(3);
                Sleep(100);
            }
            command(3);
            Sleep(100);
            observe(pi.hProcess, " mid=", 0);
        }
        command(3);
    }
    if (round >= 7) {
        DWORD poll = WaitForSingleObject(pi.hProcess, 2000);
        field(" check=", poll);
        REQUIRE(poll == WAIT_OBJECT_0);
    }
    observe(pi.hProcess, " final=", LIMIT_MS);
    REQUIRE(WaitForSingleObject(user, 0) == (round == 1 ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
#ifdef VC_SUSPEND
    DWORD thread_exit;
    REQUIRE(GetExitCodeThread(pi.hThread, &thread_exit));
    field(" tcode=", thread_exit);
#endif
    note("L");
    REQUIRE(CloseHandle(device));
    live = 0;
    note("K\r\n");
    REQUIRE(CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
    REQUIRE(CloseHandle(ready) && CloseHandle(user));
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD n = lstrlenA(cmd), suffix = sizeof child_arg - 1;
    for (DWORD round = FIRST; round <= LAST; round++) {
        select_round(round);
        if (n >= suffix && !lstrcmpiA(cmd + n - suffix, child_arg))
            child(round);
    }
    for (DWORD round = FIRST; round <= LAST; round++)
        run(round);
    note("VC DONE\r\n");
    ExitProcess(0);
}
