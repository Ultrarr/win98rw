/* SPDX-License-Identifier: GPL-2.0-or-later
 * VTTEST and TAILVXD on a disposable boot: process exits that find the
 * controller waiting for the disk, two owners of one driver, a post
 * that is still armed while the driver is opened again, and posts that
 * come very late or never. tail_run.py slows the disk down between
 * "[slow]" and "[fast]". */
#include <windows.h>

enum { LIMIT_MS = 15000, IO_BYTES = 65536, SLOW_MS = 100 };
#ifndef VT_FIRST
#define VT_FIRST 1
#endif
enum { PRIO_LOW, PRIO_HIGH };

static struct shared {
    volatile LONG beat;             /* completed reads of round 3's reader */
    volatile LONG returns;          /* workers back in application code */
    volatile DWORD pid;             /* the child of round 9's middle process */
} *shared;
static char arg[] = " /VTr0";       /* round letter, process number */
static HANDLE device = INVALID_HANDLE_VALUE;
static HANDLE file;
static BYTE *view, buffer[IO_BYTES];
static DWORD file_size;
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
    field("VT FAIL line=", line);
    field(" error=", GetLastError());
    note("\r\n");
    while (live)                    /* never unload a driver with a live wait */
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

static const char *event_name(const char *kind, DWORD round, DWORD n)
{
    static char name[8];
    name[0] = 'V'; name[1] = 'T'; name[2] = *kind;
    name[3] = 'a' + round; name[4] = '0' + n; name[5] = 0;
    return name;
}

static HANDLE new_event(const char *kind, DWORD round, DWORD n)
{
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, event_name(kind, round, n));
    REQUIRE(h && GetLastError() != ERROR_ALREADY_EXISTS);
    return h;
}

static HANDLE open_event(const char *kind, DWORD round, DWORD n)
{
    HANDLE h = OpenEventA(EVENT_ALL_ACCESS, FALSE, event_name(kind, round, n));
    REQUIRE(h);
    return h;
}

/* ------------------------------------------------------------- driver */

static void open_device(void)
{
    note("O");
    device = CreateFileA("\\\\.\\C:\\TAILVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                         FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(device != INVALID_HANDLE_VALUE);
    live = 1;
}

static void close_device(void)
{
    note("L");
    REQUIRE(CloseHandle(device));
    live = 0;
    note("K");
}

static void command(DWORD code, DWORD sem, DWORD ms)
{
    DWORD n, input[2] = { sem, ms };
    REQUIRE(DeviceIoControl(device, code, code == 1 ? NULL : input, code == 1 ? 0 : sizeof input,
                            NULL, 0, &n, NULL));
}
static void post(DWORD sem) { command(3, sem, 0); }

static DWORD WINAPI worker(void *p)
{
    DWORD n, *input = p, id = input[0];
    BOOL ok = DeviceIoControl(device, 2, input, 4 * sizeof *input, NULL, 0, &n, NULL);
    field("X", id);
    InterlockedIncrement((LONG *)&shared->returns);
    REQUIRE(ok);
    return id;
}

/* Opens the driver and leaves one thread blocked in it. */
static HANDLE block(DWORD id, DWORD sem, DWORD post_ms, int prio)
{
    static DWORD input[4];
    HANDLE gate = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD (WINAPI *open_vxd)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(gate && open_vxd);
    open_device();
    command(1, 0, 0);
    input[0] = id;
    input[1] = open_vxd(gate);
    input[2] = sem;
    input[3] = post_ms;
    REQUIRE(input[1]);
    DWORD tid;
    HANDLE thread = CreateThread(NULL, 0, worker, input, CREATE_SUSPENDED, &tid);
    REQUIRE(thread);
    REQUIRE(SetThreadPriority(thread, prio == PRIO_HIGH ? THREAD_PRIORITY_HIGHEST : THREAD_PRIORITY_NORMAL));
    REQUIRE(ResumeThread(thread) == 1);
    REQUIRE(WaitForSingleObject(gate, LIMIT_MS) == WAIT_OBJECT_0);
    return thread;
}

/* --------------------------------------------------------------- disk */

static void open_file(void)
{
    file = CreateFileA("C:\\VTDATA.BIN", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    file_size = GetFileSize(file, NULL);
    REQUIRE(file_size >= 64 * IO_BYTES && !(file_size % IO_BYTES));
}

/* The file is larger than the cache, so every round reads the disk. */
static void read_once(void)
{
    static DWORD at;
    DWORD got;
    if (at == file_size) {
        at = 0;
        REQUIRE(SetFilePointer(file, 0, NULL, FILE_BEGIN) == 0);
    }
    REQUIRE(ReadFile(file, buffer, IO_BYTES, &got, NULL) && got == IO_BYTES);
    at += got;
}

static void touch_once(void)
{
    static DWORD at;
    *(volatile BYTE *)(view + at);
    at = (at + 4096) % file_size;
}

/* Returns once a few operations take as long as the slowed disk. */
static void until_slow(void (*once)(void), DWORD count)
{
    note("[slow]");
    for (DWORD slow = 0; slow < 3;) {
        DWORD t = GetTickCount();
        for (DWORD i = 0; i < count; i++)
            once();
        if (GetTickCount() - t >= SLOW_MS)
            slow++;
    }
}

static DWORD WINAPI reader(void *ready)
{
    until_slow(read_once, 1);
    SetEvent(ready);
    for (;;) {
        read_once();
        InterlockedIncrement((LONG *)&shared->beat);
    }
    return 0;
}

/* ---------------------------------------------------------- processes */

struct target { HANDLE process, ready; DWORD code; };

static void launch(struct target *t, DWORD round, DWORD n, DWORD code)
{
    char path[MAX_PATH], cmd[MAX_PATH + sizeof arg + 2];
    DWORD len = GetModuleFileNameA(NULL, path, sizeof path);
    REQUIRE(len && len < sizeof path);
    arg[sizeof arg - 3] = 'a' + round;
    arg[sizeof arg - 2] = '0' + n;
    cmd[0] = '"';
    for (DWORD i = 0; i < len; i++)
        cmd[1 + i] = path[i];
    cmd[1 + len] = '"';
    for (DWORD i = 0; i < sizeof arg; i++)
        cmd[2 + len + i] = arg[i];
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    si.cb = sizeof si;
    t->ready = new_event("R", round, n);
    t->code = code;
    note("Y");
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    REQUIRE(CloseHandle(pi.hThread));
    t->process = pi.hProcess;
    REQUIRE(WaitForSingleObject(t->ready, 4 * LIMIT_MS) == WAIT_OBJECT_0);
    note("!");
}

static void observe(struct target *t, const char *label, DWORD timeout)
{
    DWORD state = WaitForSingleObject(t->process, timeout), code = (DWORD)-1;
    BOOL ok = GetExitCodeProcess(t->process, &code);
    field(label, state);
    field(" code=", code);
    note(" ");
    REQUIRE(ok && code == t->code && state == (timeout ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
}

static void terminate(struct target *t)
{
    note("Z");
    BOOL ok = TerminateProcess(t->process, t->code);
    field(" term=", !!ok);
    REQUIRE(ok);
    observe(t, " wait=", 0);
}

static void finish(struct target *t)
{
    observe(t, " final=", LIMIT_MS);
    REQUIRE(CloseHandle(t->process) && CloseHandle(t->ready));
}

static DWORD WINAPI fresh_thread(void *never)
{
    DWORD t = GetTickCount();
    REQUIRE(WaitForSingleObject(never, 600) == WAIT_TIMEOUT);
    return GetTickCount() - t >= 590;
}

/* ------------------------------------------------------------- rounds */

enum { READ = 1, MAPPED, OTHER, OWNERS, SHARED, RANKED, REOPEN, SELF, ORPHAN, ARMED, LOST, AGAIN };

static void child(DWORD round, DWORD n)
{
    HANDLE ready = open_event("R", round, n);
    struct target t;
    HANDLE thread = NULL;
    if (round == ORPHAN && !n) {    /* the middle process never posts */
        open_device();
        launch(&t, ORPHAN, 1, 77);
        REQUIRE(SetEvent(ready));
        REQUIRE(WaitForSingleObject(open_event("G", ORPHAN, 0), LIMIT_MS) == WAIT_OBJECT_0);
        terminate(&t);
        ExitProcess(5);
    }
    if (round == OWNERS)
        block(n + 1, n, 0, PRIO_LOW);
    else if (round == LOST)
        block(n + 1, n ? 0 : 2, 0, PRIO_LOW);
    else
        thread = block(n + 1, 0, round == REOPEN ? 2500 : 0,
                       round == RANKED && n ? PRIO_HIGH : PRIO_LOW);
    if (round == READ) {
        open_file();
        until_slow(read_once, 1);
        REQUIRE(SetEvent(ready));
        for (;;)
            read_once();
    }
    if (round == MAPPED) {
        open_file();
        HANDLE map = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
        REQUIRE(map && (view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)) != NULL);
        until_slow(touch_once, 8);
        REQUIRE(SetEvent(ready));
        for (;;)
            touch_once();
    }
    if (round == OTHER) {
        DWORD tid;
        open_file();
        REQUIRE(CreateThread(NULL, 0, reader, ready, 0, &tid));
        Sleep(INFINITE);
    }
    if (round == ORPHAN)
        shared->pid = GetCurrentProcessId();
    REQUIRE(SetEvent(ready));
    if (round == SELF) {
        REQUIRE(WaitForSingleObject(open_event("G", SELF, 0), LIMIT_MS) == WAIT_OBJECT_0);
        note("E");
        ExitProcess(42);
    }
    if ((round == RANKED && n) || round == ARMED || (round == AGAIN && !n)) {
        REQUIRE(WaitForSingleObject(thread, LIMIT_MS) == WAIT_OBJECT_0);
        ExitProcess(42);
    }
    for (;;)
        Sleep(30000);
}

static void run(DWORD round)
{
    struct target a, b;
    DWORD returns = 0;
    field("VT r=", round);
    note(" ");
    shared->returns = shared->beat = 0;
    if (round == READ || round == MAPPED || round == OTHER) {
        open_device();
        launch(&a, round, 0, 77);
        Sleep(250);
        terminate(&a);
        if (round == OTHER) {
            DWORD tid, code;
            HANDLE never = CreateEventA(NULL, TRUE, FALSE, NULL);
            Sleep(30);
            /* While the stopped reader's last request is still at the
             * disk, a new thread takes over what it leaves behind. */
            HANDLE h = CreateThread(NULL, 0, fresh_thread, never, 0, &tid);
            REQUIRE(h && WaitForSingleObject(h, LIMIT_MS) == WAIT_OBJECT_0 && GetExitCodeThread(h, &code));
            field(" fresh=", code);
            LONG beat = shared->beat;
            Sleep(600);
            field(" beat=", (DWORD)(shared->beat - beat));
            REQUIRE(CloseHandle(h) && CloseHandle(never));
        } else
            Sleep(700);
        observe(&a, " held=", 0);
        note("[fast]");
        post(0);
        finish(&a);
        close_device();
    } else if (round == OWNERS || round == SHARED) {
        open_device();
        launch(&a, round, 0, 77);
        launch(&b, round, 1, 78);
        terminate(&a);
        terminate(&b);
        post(round == OWNERS ? 1 : 0);
        HANDLE both[2] = { a.process, b.process };
        DWORD first = WaitForMultipleObjects(2, both, FALSE, LIMIT_MS);
        REQUIRE(first < 2);
        field(" first=", first + 1);
        struct target *other = first ? &a : &b;
        finish(first ? &b : &a);
        Sleep(200);
        observe(other, " mid=", 0);
        post(0);
        finish(other);
        close_device();
    } else if (round == RANKED) {
        returns = 1;
        open_device();
        launch(&a, round, 0, 77);
        launch(&b, round, 1, 42);
        post(0);
        finish(&b);
        terminate(&a);
        post(0);
        finish(&a);
        close_device();
    } else if (round == REOPEN) {
        open_device();
        launch(&a, round, 0, 77);
        terminate(&a);
        close_device();
        open_device();
        finish(&a);
        close_device();
    } else if (round == SELF) {
        HANDLE go = new_event("G", round, 0);
        open_device();
        launch(&a, round, 0, 42);
        REQUIRE(SetEvent(go));
        Sleep(300);
        observe(&a, " wait=", 0);
        Sleep(6500);
        observe(&a, " held=", 0);
        post(0);
        finish(&a);
        close_device();
        REQUIRE(CloseHandle(go));
    } else if (round == ORPHAN) {
        HANDLE go = new_event("G", round, 0);
        launch(&a, round, 0, 5);
        b.code = 77;
        b.ready = new_event("Q", round, 0);
        b.process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_INFORMATION, FALSE, shared->pid);
        REQUIRE(b.process);
        REQUIRE(SetEvent(go));
        finish(&a);
        Sleep(300);
        observe(&b, " orphan=", 0);
        open_device();
        post(0);
        finish(&b);
        close_device();
        REQUIRE(CloseHandle(go));
    } else if (round == ARMED) {
        returns = 1;
        open_device();
        command(4, 0, 1500);
        close_device();
        open_device();
        Sleep(2500);
        launch(&a, round, 0, 42);
        finish(&a);
        close_device();
    } else if (round == LOST) {
        open_device();
        launch(&a, round, 0, 77);
        launch(&b, round, 1, 78);
        terminate(&a);
        terminate(&b);
        post(0);
        finish(&b);
        DWORD start = GetTickCount();
        while (GetTickCount() - start < 31500)
            REQUIRE(WaitForSingleObject(a.process, 500) == WAIT_TIMEOUT);
        observe(&a, " late=", 0);
        field("ms=", GetTickCount() - start);
    } else {                        /* AGAIN: the next Win32 session */
        returns = 1;
        open_device();
        launch(&a, round, 0, 42);
        post(0);
        finish(&a);
        launch(&b, round, 1, 78);
        terminate(&b);
        post(0);
        finish(&b);
        close_device();
    }
    REQUIRE((DWORD)shared->returns == returns);
    note("\r\n");
}

static int ends_with(const char *s, const char *end)
{
    DWORD n = lstrlenA(s), k = lstrlenA(end);
    return n >= k && !lstrcmpiA(s + n - k, end);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "VTSHARED");
    REQUIRE(map && (shared = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0)) != NULL);
    for (DWORD round = READ; round <= AGAIN; round++)
        for (DWORD n = 0; n < 2; n++) {
            arg[sizeof arg - 3] = 'a' + round;
            arg[sizeof arg - 2] = '0' + n;
            if (ends_with(cmd, arg))
                child(round, n);
        }
    if (ends_with(cmd, "/AGAIN")) {
        run(AGAIN);
        note("VT AGAIN DONE\r\n");
        ExitProcess(0);
    }
#ifdef VT_LOST
    run(LOST);
    note("VT HELD\r\n");
    /* The first win98rw process ends all of them. On SE the desktop
     * goes on, so ask for a restart with the waiter still there. */
    if (!ends_with(cmd, "/T")) {
        BOOL (WINAPI *exit_windows)(UINT, DWORD) =
            (void *)GetProcAddress(LoadLibraryA("USER32.DLL"), "ExitWindowsEx");
        REQUIRE(exit_windows && exit_windows(EWX_REBOOT, 0));
    }
#else
    for (DWORD round = VT_FIRST; round <= ARMED; round++)
        run(round);
    note("VT DONE\r\n");
#endif
    ExitProcess(0);
}
