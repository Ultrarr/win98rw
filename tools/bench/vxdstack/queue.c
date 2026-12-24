/* SPDX-License-Identifier: GPL-2.0-or-later
 * One disposable boot, one instance, QEMU debugcon at 0xe9. Run the
 * same client and driver on SE to observe the policy before asserting it.
 */
#define TAG "VQ"
#include "lab.h"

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

static void command(DWORD code)
{
    REQUIRE(call_vxd(control, code, NULL, 0));
}

static struct report read_report(void)
{
    struct report r = {0};
    read_counts(control, 4, &r, sizeof r);
    return r;
}

static DWORD WINAPI wait_one(void *arg)
{
    struct waiter *w = arg;
    DWORD in[2] = {w->id, w->event};
    return call_vxd(w->device, 2, in, 2) ? w->id : 0;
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
    busy = 1;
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
    busy = 0;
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
    DWORD (WINAPI *open_event)(HANDLE) = event_opener();
    control = open_vxd("\\\\.\\C:\\QUEUEVXD.VXD");
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        w->device = open_vxd("\\\\.\\QUEUEVXD");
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
