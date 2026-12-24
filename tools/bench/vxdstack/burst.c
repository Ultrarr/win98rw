/* SPDX-License-Identifier: GPL-2.0-or-later
 * BURSTVXD on a disposable SE or win98rw boot. One client per boot. */
#define TAG "VB"
#include "lab.h"

enum { N = 3, LIMIT_MS = 6500 };
struct report {
    DWORD joins, gates, posts, returns, order, noise, timers;
};
struct waiter {
    HANDLE device, gate, thread;
    DWORD id, event;
};
static struct waiter waiters[N];
static volatile DWORD returned[N];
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

static void show(struct report r, DWORD round)
{
    field(" joined=", r.joins);
    field(" gates=", r.gates);
    field(" posts=", r.posts);
    field(" returns=", r.returns);
    field(" order=", r.order);
    field(" noise=", r.noise);
    field(" timers=", r.timers);
    if (round == 3) {
        DWORD code = ~0u;
        HANDLE victim = waiters[1].thread;
        DWORD state = WaitForSingleObject(victim, 0);
        GetExitCodeThread(victim, &code);
        field(" mask=", returned[0] | (returned[1] << 1) | (returned[2] << 2));
        field(" final=", state);
        field(" code=", code);
    }
    note("\r\n");
}

static DWORD WINAPI wait_one(void *arg)
{
    const struct waiter *w = arg;
    DWORD in[2] = {w->id, w->event};
    if (!call_vxd(w->device, 2, in, 2))
        return 0;
    returned[w->id - 1] = 1;
    return w->id;
}

/* Keep the controller in the EXE between sparse clock samples. Both
 * callbacks can interrupt ring 3 before any wait, yield or driver call. */
static void spin(void)
{
    DWORD start = GetTickCount();
    do {
        DWORD cycles = 65536;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(cycles) :: "cc");
    } while ((LONG)(GetTickCount() - start) < 1500);
}

static void run(DWORD round)
{
    static const int priority[N] = {
        THREAD_PRIORITY_LOWEST, THREAD_PRIORITY_HIGHEST, THREAD_PRIORITY_NORMAL
    };
    HANDLE pending[N];
    DWORD count = N;
    field("VB r=", round);
    note(" ");
    command(1);
    busy = 1;
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        returned[i] = 0;
        DWORD tid;
        REQUIRE(WaitForSingleObject(w->gate, 0) == WAIT_TIMEOUT);
        w->thread = CreateThread(NULL, 0, wait_one, w, CREATE_SUSPENDED, &tid);
        REQUIRE(w->thread && SetThreadPriority(w->thread, priority[i]));
        REQUIRE(GetThreadPriority(w->thread) == priority[i] && ResumeThread(w->thread) == 1);
        REQUIRE(WaitForSingleObject(w->gate, LIMIT_MS) == WAIT_OBJECT_0);
        pending[i] = w->thread;
    }
    struct report r = read_report();
    REQUIRE(r.joins == N && r.gates == N && !r.posts && !r.returns && !r.order && !r.noise && !r.timers);
    if (round == 2) {
        command(7);
        spin();
    } else if (round == 3) {
        HANDLE victim = waiters[1].thread;
        DWORD code = ~0u;
        note(" term=");
        BOOL ok = TerminateThread(victim, 77);
        DWORD state = WaitForSingleObject(victim, 0);
        BOOL got = GetExitCodeThread(victim, &code);
        field("", !!ok);
        field(" wait=", state);
        field(" code=", code);
        note(" ");
        REQUIRE(ok && got && (state == WAIT_TIMEOUT || state == WAIT_OBJECT_0));
        command(8);
        if (state == WAIT_TIMEOUT) {
            /* An exit code can be visible while the victim still owns
             * a blocked VxD call. Observe both handles before post 3. */
            DWORD mid = WaitForMultipleObjects(2, pending + 1, TRUE, LIMIT_MS);
            DWORD victim_state = WaitForSingleObject(victim, 0);
            DWORD first = WaitForSingleObject(pending[0], 0);
            field(" mid=", mid);
            field(" victim=", victim_state);
            field(" first=", first);
            note(" ");
            command(3);
        } else {
            count = 2;
        }
    } else {
        command(6);
    }
    DWORD done = WaitForMultipleObjects(N, pending, TRUE, LIMIT_MS);
    r = read_report();
    if (done != WAIT_OBJECT_0) {
        field(" join=", done);
        for (DWORD i = 0; i < N; i++) {
            DWORD code = ~0u;
            GetExitCodeThread(waiters[i].thread, &code);
            field(" exit=", code);
        }
        show(r, round);
        REQUIRE(0);
    }
    command(5);
    busy = 0;
    show(r, round);
    for (DWORD i = 0; i < N; i++) {
        DWORD code;
        REQUIRE(GetExitCodeThread(waiters[i].thread, &code));
        if (round != 3 || i != 1)
            REQUIRE(returned[i] && code == i + 1);
    }
    REQUIRE(r.joins == N && r.gates == N && r.posts == count && r.returns == count);
    REQUIRE(r.noise == (round == 2) && r.timers == (round == 2));
    /* Burst returns can differ from the order in which Win32 observes
     * thread exits. Require each surviving ID exactly once. */
    DWORD mask = count == 2 ? 0xAu : 0xEu;
    for (DWORD order = r.order; order; order /= 10) {
        DWORD bit = 1u << (order % 10);
        REQUIRE(mask & bit);
        mask ^= bit;
    }
    REQUIRE(!mask);
    for (DWORD i = 0; i < N; i++)
        REQUIRE(CloseHandle(waiters[i].thread));
}

void WINAPI start(void)
{
    DWORD (WINAPI *open_event)(HANDLE) = event_opener();
    control = open_vxd("\\\\.\\C:\\BURSTVXD.VXD");
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        w->device = open_vxd("\\\\.\\BURSTVXD");
        w->id = i + 1;
        w->gate = CreateEventA(NULL, FALSE, FALSE, NULL);
        REQUIRE(w->gate && (w->event = open_event(w->gate)));
    }
    for (DWORD round = 1; round <= 4; round++)
        run(round);
    for (DWORD i = 0; i < N; i++) {
        REQUIRE(CloseHandle(waiters[i].gate));
        REQUIRE(CloseHandle(waiters[i].device));
    }
    REQUIRE(CloseHandle(control));
    note("VB DONE\r\n");
    ExitProcess(0);
}
