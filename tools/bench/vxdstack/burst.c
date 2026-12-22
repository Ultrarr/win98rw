/* SPDX-License-Identifier: GPL-2.0-or-later
 * BURSTVXD on a disposable SE or win98rw boot. One client per boot. */
#include <windows.h>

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
static int armed;

static void note(const char *s)
{
    for (; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static void field(const char *s, DWORD n)
{
    char buf[11], *p = buf + sizeof buf;
    *--p = 0;
    do {
        *--p = '0' + n % 10;
    } while ((n /= 10));
    note(s);
    note(p);
}

static void check(int ok, DWORD line)
{
    if (ok)
        return;
    field("VB FAIL line=", line);
    note("\r\n");
    /* Keep the driver resident if a timer or a caller might still run. */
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
    DWORD in[2] = {w->id, w->event}, n;
    if (!DeviceIoControl(w->device, 2, in, sizeof in, NULL, 0, &n, NULL))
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
    armed = 1;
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
    armed = 0;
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
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(open_event);
    control = CreateFileA("\\\\.\\C:\\BURSTVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                          FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(control != INVALID_HANDLE_VALUE);
    for (DWORD i = 0; i < N; i++) {
        struct waiter *w = &waiters[i];
        w->device = CreateFileA("\\\\.\\BURSTVXD", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
        REQUIRE(w->device != INVALID_HANDLE_VALUE);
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
