/* SPDX-License-Identifier: GPL-2.0-or-later
 * RACEVXD on a disposable SE or win98rw boot. The controller runs at a
 * lower priority than both callers and never sleeps while one is
 * blocked, so a released caller always runs before the next step.
 * /T adds the round that needs the queue lab's kernel. */
#include <windows.h>

enum { N = 2, LIMIT_MS = 6500, QUIET_MS = 120, REPEATS = 64 };
enum { PLAIN, POST, COM1, EVENT, COM2, OPEN, NEST, INJECT_CHECK, INJECT_LINKED };
struct report {
    DWORD joins, posts, returns, order, strays;
};
static HANDLE control, device;
static HANDLE threads[N];
static DWORD input[N][2], started, returns;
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
    field("\r\nVR FAIL line=", line);
    field(" error=", GetLastError());
    note("\r\n");
    /* A caller may still be inside the driver. Keep it loaded. */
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

/* Stay in the EXE between samples. Interrupts and their posts then
 * arrive while the controller runs in ring 3. */
static void spin(DWORD ms)
{
    DWORD begin = GetTickCount();
    do {
        DWORD cycles = 8192;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(cycles) :: "cc");
    } while (GetTickCount() - begin < ms);
}

/* Wait for the expected number of returns, then make sure that no
 * further call completes. A dot closes each such check in the trace. */
static void settle(DWORD count)
{
    DWORD begin = GetTickCount();
    returns += count;
    while (read_report().returns < returns) {
        REQUIRE(GetTickCount() - begin < LIMIT_MS);
        spin(5);
    }
    spin(QUIET_MS);
    struct report r = read_report();
    REQUIRE(r.returns == returns && r.joins == started);
    note(".");
}

static DWORD WINAPI wait_one(void *arg)
{
    DWORD n;
    return DeviceIoControl(device, 2, arg, sizeof input[0], NULL, 0, &n, NULL) ? 1 : 0;
}

/* The operations that bring their own post, one after the other. */
static DWORD WINAPI wait_many(void *arg)
{
    static const BYTE ops[4] = {POST, COM1, EVENT, OPEN};
    DWORD *in = arg;
    for (DWORD i = 0; i < REPEATS; i++) {
        in[1] = ops[i % 4];
        if (!wait_one(in))
            return 0;
    }
    return 1;
}

static void launch(DWORD id, DWORD op, int priority, LPTHREAD_START_ROUTINE proc, DWORD joins)
{
    DWORD tid, begin = GetTickCount();
    input[id - 1][0] = id;
    input[id - 1][1] = op;
    HANDLE h = CreateThread(NULL, 0, proc, input[id - 1], CREATE_SUSPENDED, &tid);
    REQUIRE(h && SetThreadPriority(h, priority));
    threads[id - 1] = h;
    started += joins;
    REQUIRE(ResumeThread(h) == 1);
    while (read_report().joins < started) {
        REQUIRE(GetTickCount() - begin < LIMIT_MS);
        spin(5);
    }
}

static void enter(DWORD id, DWORD op, int priority)
{
    launch(id, op, priority, wait_one, 1);
}

static void begin(DWORD round)
{
    DWORD handle = 0, n = 0;
    field("VR r=", round);
    note(" ");
    started = returns = 0;
    REQUIRE(DeviceIoControl(control, 1, NULL, 0, &handle, sizeof handle, &n, NULL));
    REQUIRE(handle && n == sizeof handle);
    armed = 1;
}

static void end(void)
{
    for (DWORD i = 0; i < N; i++) {
        DWORD code = 0;
        if (!threads[i])
            continue;
        REQUIRE(WaitForSingleObject(threads[i], LIMIT_MS) == WAIT_OBJECT_0);
        REQUIRE(GetExitCodeThread(threads[i], &code) && code == 1);
        REQUIRE(CloseHandle(threads[i]));
        threads[i] = NULL;
    }
    struct report r = read_report();
    command(5);
    armed = 0;
    field(" joins=", r.joins);
    field(" posts=", r.posts);
    field(" returns=", r.returns);
    field(" strays=", r.strays);
    note("\r\n");
    REQUIRE(r.joins == started && r.posts == r.returns && r.returns == returns);
}

/* The first call brings a post of its own. The second must not find a
 * leftover token and needs the one that the controller sends. */
static void alone(DWORD round, DWORD op, DWORD code)
{
    begin(round);
    enter(1, op, THREAD_PRIORITY_NORMAL);
    settle(1);
    enter(2, PLAIN, THREAD_PRIORITY_NORMAL);
    settle(0);
    command(code);
    settle(1);
    end();
}

/* Caller 1 is blocked when caller 2 brings one post and waits as well.
 * Exactly one of them may return before the second post. */
static void contend(DWORD round, DWORD op, int priority)
{
    begin(round);
    enter(1, PLAIN, THREAD_PRIORITY_NORMAL);
    settle(0);
    enter(2, op, priority);
    settle(1);
    command(3);
    settle(1);
    end();
}

void WINAPI start(void)
{
    enum { LOW = THREAD_PRIORITY_BELOW_NORMAL, SAME = THREAD_PRIORITY_NORMAL,
           HIGH = THREAD_PRIORITY_HIGHEST };
    const char *line = GetCommandLineA();
    int lab = 0;
    for (; *line; line++)
        lab |= line[0] == '/' && line[1] == 'T';
    control = CreateFileA("\\\\.\\C:\\RACEVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                          FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(control != INVALID_HANDLE_VALUE);
    device = CreateFileA("\\\\.\\RACEVXD", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(device != INVALID_HANDLE_VALUE);
    REQUIRE(SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST));

    /* 1. A post with nobody waiting is kept for one call. */
    begin(1);
    command(3);
    settle(0);
    enter(1, PLAIN, SAME);
    settle(1);
    enter(2, PLAIN, SAME);
    settle(0);
    command(3);
    settle(1);
    end();
    /* 2-5. The caller's own call, an interrupt that is pending when the
     * wait starts, an event and an interrupt taken just before it. The
     * second caller gets a direct post, then one from ring 3 code. */
    alone(2, POST, 3);
    alone(3, COM1, 8);
    alone(4, EVENT, 3);
    alone(5, OPEN, 8);
    /* 6. Unrelated interrupts, one pending on entry, then in the
     * controller's call and in its ring 3 code. */
    begin(6);
    enter(1, COM2, SAME);
    settle(0);
    command(6);
    settle(0);
    command(7);
    settle(0);
    enter(2, COM2, SAME);
    settle(0);
    command(6);
    command(3);
    settle(1);
    command(7);
    settle(0);
    command(3);
    settle(1);
    end();
    /* 7-15. Two callers and one post while the second is entering. */
    static const int levels[3] = {SAME, HIGH, LOW};
    static const BYTE ops[3] = {POST, COM1, EVENT};
    for (DWORD i = 0; i < 9; i++)
        contend(7 + i, ops[i / 3], levels[i % 3]);
    /* 16. Three nested waits in the controller with a caller blocked. */
    begin(16);
    enter(1, PLAIN, SAME);
    settle(0);
    command(9);
    settle(0);
    command(10);
    settle(1);
    end();
    /* 17. The same inside a call that goes on to block. */
    begin(17);
    enter(1, PLAIN, SAME);
    settle(0);
    enter(2, NEST, SAME);
    settle(0);
    command(3);
    settle(1);
    command(3);
    settle(1);
    end();
    /* 18. One token for one return, many times. */
    begin(18);
    launch(1, 0, SAME, wait_many, REPEATS);
    settle(REPEATS);
    enter(2, PLAIN, SAME);
    settle(0);
    command(8);
    settle(1);
    end();
    if (lab) {
        /* 19-24. The kernel raises COM1 itself, after its last look at
         * the token count or once the caller is linked. */
        alone(19, INJECT_CHECK, 3);
        alone(20, INJECT_LINKED, 3);
        contend(21, INJECT_CHECK, SAME);
        contend(22, INJECT_LINKED, SAME);
        contend(23, INJECT_CHECK, HIGH);
        contend(24, INJECT_LINKED, LOW);
    }
    REQUIRE(CloseHandle(device));
    REQUIRE(CloseHandle(control));
    note("VR DONE\r\n");
    ExitProcess(0);
}
