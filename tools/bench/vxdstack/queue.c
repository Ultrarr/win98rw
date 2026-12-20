/* SPDX-License-Identifier: GPL-2.0-or-later
 * One disposable boot, one instance, QEMU debugcon at 0xe9. Run the
 * same client and driver on SE to observe the policy before asserting it.
 */
#include <windows.h>

enum { N = 3, LIMIT_MS = 6500 };
struct report {
    DWORD joins, signals, returns, timeouts, joined, returned, gates;
};
struct waiter {
    HANDLE device, gate, thread;
    DWORD id, event;
};
static struct waiter waiters[N];
static HANDLE control;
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
    note("VQ FAIL line=");
    number(line);
    note("\r\n");
    /* A failed join or cleanup can leave a ring-0 timer armed. Keep
     * the module loaded until the external watchdog ends this boot. */
    while (armed)
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static void command(DWORD code)
{
    DWORD n;
    REQUIRE(DeviceIoControl(control, code, NULL, 0, NULL, 0, &n, NULL));
}

static struct report read_report(void)
{
    struct report r = {0};
    DWORD n = 0;
    REQUIRE(DeviceIoControl(control, 4, NULL, 0, &r, sizeof r, &n, NULL) && n == sizeof r);
    return r;
}

static DWORD WINAPI wait_one(void *arg)
{
    struct waiter *w = arg;
    DWORD in[2] = {w->id, w->event}, n;
    return DeviceIoControl(w->device, 2, in, sizeof in, NULL, 0, &n, NULL) ? w->id : 0;
}

static int priority(char c)
{
    return c == 'H' ? THREAD_PRIORITY_HIGHEST :
           c == 'L' ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_NORMAL;
}

static void run(DWORD round, const char *enter, const char *signal)
{
    HANDLE pending[N];
    note("VQ r="); number(round);
    note(" enter="); note(enter);
    note(" signal="); note(signal);
    note(" ");
    command(1);
    armed = 1;
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        DWORD tid;
        w->thread = CreateThread(NULL, 0, wait_one, w, CREATE_SUSPENDED, &tid);
        REQUIRE(w->thread && SetThreadPriority(w->thread, priority(enter[i])));
        REQUIRE(GetThreadPriority(w->thread) == priority(enter[i]));
        pending[i] = w->thread;
        REQUIRE(ResumeThread(w->thread) == 1);
        REQUIRE(WaitForSingleObject(w->gate, LIMIT_MS) == WAIT_OBJECT_0);
    }
    struct report r = read_report();
    REQUIRE(r.joins == N && r.joined == 123 && r.gates == N && !r.signals);
    if (!r.timeouts) {
        REQUIRE(!r.returns && !r.returned);
        for (DWORD i = 0; i < N; i++) {
            HANDLE h = waiters[i].thread;
            if (enter[i] != signal[i])
                REQUIRE(SetThreadPriority(h, priority(signal[i])));
            REQUIRE(GetThreadPriority(h) == priority(signal[i]));
        }
    }

    /* At most one outstanding post. Independently match each return
     * recorded by the driver to the actual completed Win32 thread.
     * On fallback drain the threads before requesting driver cleanup. */
    DWORD order = 0;
    for (DWORD left = N; left; left--) {
        if (!r.timeouts)
            command(3);
        DWORD k = WaitForMultipleObjects(left, pending, FALSE, LIMIT_MS) - WAIT_OBJECT_0;
        REQUIRE(k < left);
        DWORD id;
        REQUIRE(GetExitCodeThread(pending[k], &id) && id >= 1 && id <= N);
        REQUIRE(waiters[id - 1].thread == pending[k]);
        order = order * 10 + id;
        pending[k] = pending[left - 1];
        r = read_report();
        if (!r.timeouts)
            REQUIRE(r.signals == N + 1 - left && r.returns == r.signals && r.returned == order);
    }
    command(5);
    armed = 0;
    note(" joined="); number(r.joined);
    note(" returned="); number(r.returned);
    note(" gates="); number(r.gates);
    note(" signals="); number(r.signals);
    note(" returns="); number(r.returns);
    note(" timeouts="); number(r.timeouts);
    note("\r\n");
    REQUIRE(r.joins == N && r.joined == 123 && r.gates == N && !r.timeouts);
    REQUIRE(r.signals == N && r.returns == N && r.returned == order);
    for (DWORD i = 0; i < N; i++)
        REQUIRE(CloseHandle(waiters[i].thread));
}

void WINAPI start(void)
{
    DWORD version = GetVersion();
    char hex[9] = {0};
    for (unsigned i = 0; i < 8; i++, version >>= 4)
        hex[7 - i] = "0123456789ABCDEF"[version & 15];
    note("VQ VERSION="); note(hex); note("\r\n");
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(open_event);
    control = CreateFileA("\\\\.\\C:\\QUEUEVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                          FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(control != INVALID_HANDLE_VALUE);
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        w->device = CreateFileA("\\\\.\\QUEUEVXD", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
        REQUIRE(w->device != INVALID_HANDLE_VALUE);
        w->id = i + 1;
        w->gate = CreateEventA(NULL, FALSE, FALSE, NULL);
        REQUIRE(w->gate && (w->event = open_event(w->gate)));
    }
    run(1, "NNN", "NNN");
    run(2, "LHN", "LHN");
    run(3, "LHN", "NLH");
    for (DWORD i = 0; i < N; i++) {
        REQUIRE(CloseHandle(waiters[i].gate));
        REQUIRE(CloseHandle(waiters[i].device));
    }
    REQUIRE(CloseHandle(control));
    note("VQ DONE\r\n");
    ExitProcess(0);
}
