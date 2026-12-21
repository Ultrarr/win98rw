/* SPDX-License-Identifier: GPL-2.0-or-later
 * G10c queue growth on a disposable 486 boot. The driver and the Win32
 * handles independently identify the waiter that consumed each token. */
#include <windows.h>

enum { N = 40, REFUSE = 0xFFFF, LIMIT_MS = 6500 };
_Static_assert(N <= MAXIMUM_WAIT_OBJECTS, "one wait set");
struct report {
    DWORD attempts, joins, gates, signals, returns, last;
};
struct waiter {
    DWORD id, event;
    HANDLE gate, thread;
};
static struct waiter waiters[N];
static HANDLE control, shared;
static int armed;

static void note(const char *s)
{
    for (; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static void number(DWORD n)
{
    char buf[11], *p = buf + sizeof buf;
    *--p = 0;
    do {
        *--p = '0' + n % 10;
    } while ((n /= 10));
    note(p);
}

static void check(int ok, DWORD line)
{
    if (ok)
        return;
    note("VQS FAIL line=");
    number(line);
    note("\r\n");
    /* Keep the VxD loaded if a gate or a caller might still be live. */
    while (armed)
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static void command(DWORD code)
{
    DWORD n;
    REQUIRE(DeviceIoControl(control, code, NULL, 0, NULL, 0, &n, NULL) && !n);
}

static void verify(DWORD joined, DWORD posts, DWORD last)
{
    struct report r;
    DWORD n = 0;
    REQUIRE(DeviceIoControl(control, 4, NULL, 0, &r, sizeof r, &n, NULL) && n == sizeof r);
    REQUIRE(r.attempts == joined && r.joins == joined && r.gates == joined);
    REQUIRE(r.signals == posts && r.returns == posts && r.last == last);
}

static DWORD WINAPI wait_one(void *arg)
{
    const struct waiter *w = arg;
    DWORD in[2] = {w->id, w->event}, n = ~0u;
    BOOL ok = DeviceIoControl(shared, 2, in, sizeof in, NULL, 0, &n, NULL);
    if (w->id == REFUSE)
        return !ok && GetLastError() == ERROR_NOT_ENOUGH_MEMORY && !n ? REFUSE : 0;
    return ok && !n ? w->id : 0;
}

/* Borrow the next caller's still-clear gate. No delayed callback should
 * be armed by the rejected request. The following real wait uses it. */
static void reject_one(void)
{
    struct waiter refused = {REFUSE, waiters[4].event, waiters[4].gate, NULL};
    DWORD tid, result;
    REQUIRE(WaitForSingleObject(refused.gate, 0) == WAIT_TIMEOUT);
    HANDLE t = CreateThread(NULL, 0, wait_one, &refused, 0, &tid);
    REQUIRE(t && WaitForSingleObject(t, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(GetExitCodeThread(t, &result) && result == REFUSE);
    REQUIRE(WaitForSingleObject(refused.gate, 0) == WAIT_TIMEOUT);
    verify(4, 0, 0);
    REQUIRE(CloseHandle(t));
}

static int level(DWORD id)
{
    return id % 3 == 0 ? THREAD_PRIORITY_HIGHEST :
           id % 3 == 1 ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_NORMAL;
}

static void priority(HANDLE thread, int target)
{
    REQUIRE(SetThreadPriority(thread, target));
    REQUIRE(GetThreadPriority(thread) == target);
}

static void run(DWORD round)
{
    HANDLE pending[N];
    DWORD order[N], expected[N], count = 0, rejected = 0;
    command(1);
    armed = 1;
    verify(0, 0, 0);
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        DWORD tid;
        w->thread = CreateThread(NULL, 0, wait_one, w, CREATE_SUSPENDED, &tid);
        REQUIRE(w->thread);
        priority(w->thread, round == 1 ? level(w->id) : THREAD_PRIORITY_NORMAL);
        pending[i] = w->thread;
        REQUIRE(ResumeThread(w->thread) == 1);
        REQUIRE(WaitForSingleObject(w->gate, LIMIT_MS) == WAIT_OBJECT_0);
        verify(i + 1, 0, 0);
        if (round == 1 && i == 3) {
            reject_one();
            rejected++;
        }
        REQUIRE(WaitForMultipleObjects(i + 1, pending, FALSE, 0) == WAIT_TIMEOUT);
    }

    /* First erase all entry priorities, then in round two assign them
     * only after parking. Enumerate equal-priority waiters in entry order. */
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        priority(w->thread, round == 1 ? THREAD_PRIORITY_NORMAL : level(w->id));
    }
    for (int p = THREAD_PRIORITY_HIGHEST; p >= THREAD_PRIORITY_LOWEST; p--)
        for (DWORD id = 1; id <= N; id++)
            if ((round == 1 ? THREAD_PRIORITY_NORMAL : level(id)) == p)
                expected[count++] = id;
    REQUIRE(count == N);
    for (DWORD i = 0; i < N; i++) {
        DWORD left = N - i;
        REQUIRE(WaitForMultipleObjects(left, pending, FALSE, 0) == WAIT_TIMEOUT);
        command(3);
        DWORD k = WaitForMultipleObjects(left, pending, FALSE, LIMIT_MS) - WAIT_OBJECT_0;
        REQUIRE(k < left);
        DWORD id;
        REQUIRE(GetExitCodeThread(pending[k], &id) && id == expected[i]);
        REQUIRE(waiters[id - 1].thread == pending[k]);
        verify(N, i + 1, id);
        order[i] = id;
        pending[k] = pending[left - 1];
    }
    command(5);
    armed = 0;
    for (DWORD i = 0; i < N; i++)
        REQUIRE(CloseHandle(waiters[i].thread));
    note("VQS r="); number(round);
    note(" joined="); number(N);
    note(" gates="); number(N);
    note(" rejected="); number(rejected);
    note(" posts="); number(N);
    note(" returns="); number(N);
    note(" order=");
    for (DWORD i = 0; i < N; i++) {
        if (i)
            note(",");
        number(order[i]);
    }
    note("\r\n");
}

void WINAPI start(void)
{
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(open_event);
    control = CreateFileA("\\\\.\\C:\\SCALEVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                          FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(control != INVALID_HANDLE_VALUE);
    shared = CreateFileA("\\\\.\\SCALEVXD", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(shared != INVALID_HANDLE_VALUE);
    for (DWORD i = 0; i < N; i++) {
        waiters[i].id = i + 1;
        waiters[i].gate = CreateEventA(NULL, FALSE, FALSE, NULL);
        REQUIRE(waiters[i].gate);
    }
    /* Resolve the ring-0 handles after creating the entire event set. */
    for (DWORD i = 0; i < N; i++) {
        waiters[i].event = open_event(waiters[i].gate);
        REQUIRE(waiters[i].event);
    }
    run(1);
    run(2);
    for (DWORD i = 0; i < N; i++)
        REQUIRE(CloseHandle(waiters[i].gate));
    REQUIRE(CloseHandle(shared));
    REQUIRE(CloseHandle(control));
    note("VQS DONE\r\n");
    ExitProcess(0);
}
