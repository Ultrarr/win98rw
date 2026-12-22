/* SPDX-License-Identifier: GPL-2.0-or-later
 * VOTEST with OWNRVXD and OWNRVXB on a disposable boot. Each waiter
 * checks the driver's view of its call and its own Win32 thread state.
 * VO_FIRST and VO_LAST select the rounds. Rounds 0 and 2 to 4 make the
 * driver fault on purpose. */
#include <windows.h>

#ifndef VO_FIRST
#define VO_FIRST 0
#define VO_LAST 4
#endif
enum { LIMIT_MS = 20000, WORKERS = 3 };
enum { PLAIN, EARLY, LATE, FREED };

static char child_arg[] = " /VOC00";            /* round, child */
static char ready_name[] = "VOREADY00", done_name[] = "VODONE00";
static HANDLE device, done;
static DWORD tls, round_no, child_no;

/* At the same linear addresses in both children of round 1. */
static struct call {
    DWORD in[12];
    DWORD out[16];
    DWORD got, error, kind;
    DWORD exc, exc_addr;
    BOOL ok, raised;
    DWORD context;                              /* mismatch bits below */
    DWORD *reply;
    HANDLE thread, gate;
} calls[WORKERS];

static void put(char c) { __asm__ volatile ("outb %0, $0xe9" :: "a"(c)); }
static void note(const char *s) { while (*s) put(*s++); }

static void hex(const char *s, DWORD v)
{
    note(s);
    int n = 28;
    while (n && !(v >> n))
        n -= 4;
    for (; n >= 0; n -= 4)
        put("0123456789abcdef"[v >> n & 15]);
}

static void check(int ok, DWORD line)
{
    if (ok)
        return;
    hex("\r\nVO FAIL line=", line);
    hex(" error=", GetLastError());
    note("\r\n");
    for (;;)
        Sleep(30000);           /* a live wait must not lose its driver */
}
#define REQUIRE(x) check(!!(x), __LINE__)

/* ------------------------------------------- structured exceptions */

struct frame { struct frame *next; void *handler; DWORD esp, ebp, resume; };
int guarded(void (*body)(void *), void *arg, void *handler);
__asm__(".text\n"
        ".globl _guarded\n"
        "_guarded:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "subl $20, %esp\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, 0(%esp)\n\t"
        "movl 16(%ebp), %eax\n\t"
        "movl %eax, 4(%esp)\n\t"
        "movl %esp, 8(%esp)\n\t"
        "movl %ebp, 12(%esp)\n\t"
        "movl $1f, 16(%esp)\n\t"
        "movl %esp, %fs:0\n\t"
        "pushl 12(%ebp)\n\t"
        "call *8(%ebp)\n\t"
        "addl $4, %esp\n\t"
        "xorl %eax, %eax\n\t"
        "jmp 2f\n"
        "1:\n\t"
        "movl $1, %eax\n"
        "2:\n\t"
        "movl 0(%esp), %ecx\n\t"
        "movl %ecx, %fs:0\n\t"
        "addl $20, %esp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret");

/* The thread keeps its own record: the TLS slot must still lead there. */
static EXCEPTION_DISPOSITION __cdecl caught(EXCEPTION_RECORD *r, void *where, CONTEXT *c, void *dc)
{
    (void)dc;
    if (r->ExceptionFlags & 6)
        return ExceptionContinueSearch;
    struct call *p = TlsGetValue(tls);
    p->exc = r->ExceptionCode;
    p->exc_addr = r->NumberParameters >= 2 ? r->ExceptionInformation[1] : 0;
    RtlUnwind(where, NULL, r, 0);
    struct frame *f = where;
    c->Esp = f->esp;
    c->Ebp = f->ebp;
    c->Eip = f->resume;
    return ExceptionContinueExecution;
}

/* ----------------------------------------------------- thread state */

struct image { WORD cw, p0, sw, p1, tags, p2; DWORD ip[4]; BYTE st[80]; };
_Static_assert(sizeof(struct image) == 108, "486 FNSAVE layout");

static void ioctl(void *arg)
{
    struct call *p = arg;
    p->ok = DeviceIoControl(device, p->kind, p->in, p->kind == 4 ? 4 : sizeof p->in,
                            p->kind == 4 ? NULL : p->reply, p->kind == 4 ? 0 : sizeof p->out,
                            &p->got, NULL);
    p->error = p->ok ? 0 : GetLastError();
}

/* Two live x87 values and a rounding mode that belong to this call
 * alone, with FS, the TEB, a TLS slot, the thread ID and DF. */
static void issue(struct call *p, DWORD who)
{
    static const WORD modes[4] = { 0x037f, 0x077f, 0x0b7f, 0x0f7f };
    WORD cw = modes[who & 3], fs0, fs1;
    LONG a = (LONG)(1000 + who), b = -(LONG)(77 + who);
    DWORD teb0, teb1, flags, id = GetCurrentThreadId();
    struct image old, before, after;
    REQUIRE(TlsSetValue(tls, p));
    __asm__ volatile ("mov %%fs, %0; movl %%fs:0x18, %1" : "=r"(fs0), "=r"(teb0));
    __asm__ volatile ("fnsave %0; fwait" : "=m"(old) :: "memory");
    __asm__ volatile ("fldcw %1; fildl %2; fildl %3; fdivrp; fildl %3; fnsave %0; fwait; frstor %0"
                      : "=m"(before) : "m"(cw), "m"(a), "m"(b) : "memory");
    p->raised = guarded(ioctl, p, caught);
    __asm__ volatile ("fnsave %0; fwait; frstor %1" : "=m"(after) : "m"(old) : "memory");
    __asm__ volatile ("pushfl; popl %0; cld" : "=r"(flags) :: "cc");
    __asm__ volatile ("mov %%fs, %0; movl %%fs:0x18, %1" : "=r"(fs1), "=r"(teb1));
    DWORD bad = 0;
    if (after.cw != before.cw || (after.cw & 0xc00) != (cw & 0xc00))
        bad |= 1;
    if ((after.sw & 0x3800) != (before.sw & 0x3800) || after.tags != before.tags)
        bad |= 2;
    for (int i = 0; i < 20; i++)                /* ST0 and ST1 */
        if (after.st[i] != before.st[i])
            bad |= 4;
    if (fs0 != fs1 || teb0 != teb1)
        bad |= 8;
    if (TlsGetValue(tls) != p || GetCurrentThreadId() != id)
        bad |= 16;
    if (flags & 0x400)
        bad |= 32;
    p->context = bad;
}

static DWORD pattern(DWORD child, DWORD id, DWORD i)
{
    return (round_no << 28) ^ (child << 24) ^ (id << 16) ^ (i * 0x1357u + 0x2468);
}

/* Release only when every thread of the round exists. A new stack could
 * otherwise turn the bad address into a good one. */
static void take(void *p) { REQUIRE(VirtualFree(p, 0, MEM_RELEASE)); }

static DWORD WINAPI worker(void *arg)
{
    struct call *p = arg;
    if (p->in[2] == EARLY)
        take((void *)p->in[3]);
    issue(p, child_no * WORKERS + p->in[0]);
    REQUIRE(SetEvent(done));
    return 0;
}

/* ------------------------------------------------------- one process */

static void open_device(DWORD child)
{
    device = CreateFileA(child == 2 ? "\\\\.\\C:\\OWNRVXB.VXD" : "\\\\.\\C:\\OWNRVXD.VXD",
                         0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(device != INVALID_HANDLE_VALUE);
}

static void command(DWORD code)
{
    DWORD n;
    REQUIRE(DeviceIoControl(device, code, NULL, 0, NULL, 0, &n, NULL));
}

/* Start call `id` and return once it is blocked, or has faulted. */
static void begin(DWORD id, DWORD op, void *target)
{
    struct call *p = &calls[id - 1];
    p->kind = 2;
    p->gate = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD (WINAPI *open_event)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(p->gate && open_event);
    p->in[0] = id;
    p->in[1] = open_event(p->gate);
    p->in[2] = op;
    p->in[3] = (DWORD)target;
    p->reply = op == FREED ? target : p->out;
    for (DWORD i = 0; i < 8; i++)
        p->in[4 + i] = pattern(child_no, id, i);
    REQUIRE(p->in[1]);
    DWORD tid;
    p->thread = CreateThread(NULL, 0, worker, p, CREATE_SUSPENDED, &tid);
    REQUIRE(p->thread && SetThreadPriority(p->thread, THREAD_PRIORITY_HIGHEST));
    REQUIRE(ResumeThread(p->thread) == 1);
    if (op == EARLY)
        return;
    REQUIRE(WaitForSingleObject(p->gate, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(p->thread, 0) == WAIT_TIMEOUT);
}

static void report(DWORD id)
{
    struct call *p = &calls[id - 1];
    REQUIRE(WaitForSingleObject(p->thread, LIMIT_MS) == WAIT_OBJECT_0);
    DWORD data = 0;
    for (DWORD i = 0; i < 8; i++) {
        if (p->in[4 + i] != pattern(child_no, id, i))
            data |= 1;
        if (!p->raised && p->reply[15 - i] != pattern(child_no, id, i))
            data |= 2;
        if (p->raised && p->reply == p->out && p->out[15 - i])
            data |= 4;
    }
    hex("VO c=", child_no);
    hex(" id=", id);
    hex(" op=", p->in[2]);
    if (p->raised) {
        hex(" exc=", p->exc);
        hex(" at=", p->exc_addr - p->in[3]);    /* 0: the freed page's start */
    } else {
        hex(" err=", p->error);
        hex(" got=", p->got);
        hex(" mask=", p->reply[1]);
        hex(" in=", p->reply[2]);
        hex(" cr3=", p->reply[3]);
        hex(" fl=", p->reply[4] & 0x600);
        put(',');
        hex("", p->reply[5] & 0x600);
        REQUIRE(p->reply[0] == id && p->reply[2] == (DWORD)p->in);
    }
    hex(" data=", data);
    hex(" ctx=", p->context);
    note("\r\n");
    REQUIRE(CloseHandle(p->thread) && CloseHandle(p->gate));
}

/* The same bad address through a service on the ordinary boot stack. */
static void fault_here(void *target)
{
    static struct call here;
    here.kind = 4;
    here.in[0] = (DWORD)target;
    issue(&here, 7);
    hex("VO here exc=", here.raised ? here.exc : 0);
    hex(" at=", here.exc_addr - (DWORD)target);
    hex(" ctx=", here.context);
    note("\r\n");
}

static void *page(void)
{
    void *p = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(p);
    *(volatile DWORD *)p = 0;
    return p;
}

static void child(void)
{
    static const BYTE ops[5][WORKERS] = {
        {0}, {PLAIN, PLAIN}, {LATE, PLAIN, EARLY}, {FREED, PLAIN}, {LATE, PLAIN, FREED}
    };
    static const BYTE count[5] = { 0, 2, 3, 2, 3 };
    HANDLE ready = OpenEventA(EVENT_ALL_ACCESS, FALSE, ready_name);
    done = OpenEventA(EVENT_MODIFY_STATE, FALSE, done_name);
    REQUIRE(ready && done);
    open_device(child_no);
    command(1);
    void *gone[WORKERS] = {0};
    for (DWORD i = 0; i < count[round_no]; i++) {
        BYTE op = ops[round_no][i];
        if (op != PLAIN)
            gone[i] = page();
        begin(i + 1, op, gone[i]);
        if (op == EARLY)
            REQUIRE(WaitForSingleObject(calls[i].thread, LIMIT_MS) == WAIT_OBJECT_0);
    }
    /* The calls are parked. Take their memory away from this thread. */
    for (DWORD i = 0; i < count[round_no]; i++)
        if (gone[i] && ops[round_no][i] != EARLY)
            take(gone[i]);
    if (round_no == 2)
        fault_here(gone[0]);
    REQUIRE(SetEvent(ready));
    if (round_no == 4)
        for (;;)
            Sleep(30000);
    /* Report when every call has ended and the parent posts no more. The
     * driver's marks and the other child's lines stay apart from ours. */
    for (DWORD i = 0; i < count[round_no]; i++)
        REQUIRE(WaitForSingleObject(calls[i].thread, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(ready, LIMIT_MS) == WAIT_OBJECT_0);
    for (DWORD i = 0; i < count[round_no]; i++)
        report(i + 1);
    REQUIRE(CloseHandle(device));
    ExitProcess(40 + child_no);
}

/* ------------------------------------------------------- the parent */

static void name(DWORD r, DWORD c)
{
    child_arg[sizeof child_arg - 3] = ready_name[sizeof ready_name - 3] =
        done_name[sizeof done_name - 3] = (char)('0' + r);
    child_arg[sizeof child_arg - 2] = ready_name[sizeof ready_name - 2] =
        done_name[sizeof done_name - 2] = (char)('0' + c);
}

static struct peer { HANDLE device, process, ready, done; } peers[3];

static void launch(DWORD c)
{
    struct peer *p = &peers[c];
    char path[MAX_PATH], cmd[MAX_PATH + 16];
    name(round_no, c);
    REQUIRE(GetModuleFileNameA(NULL, path, sizeof path));
    lstrcpyA(cmd, path);
    lstrcatA(cmd, child_arg);
    p->ready = CreateEventA(NULL, FALSE, FALSE, ready_name);
    p->done = CreateEventA(NULL, FALSE, FALSE, done_name);
    REQUIRE(p->ready && p->done);
    open_device(c);
    p->device = device;
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    si.cb = sizeof si;
    REQUIRE(CreateProcessA(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi));
    CloseHandle(pi.hThread);
    p->process = pi.hProcess;
    REQUIRE(WaitForSingleObject(p->ready, LIMIT_MS) == WAIT_OBJECT_0);
}

static void post(DWORD c, DWORD code)
{
    device = peers[c].device;
    command(code);
}

static void finish(DWORD c, DWORD expected)
{
    struct peer *p = &peers[c];
    DWORD code;
    REQUIRE(SetEvent(p->ready));
    REQUIRE(WaitForSingleObject(p->process, LIMIT_MS) == WAIT_OBJECT_0);
    REQUIRE(GetExitCodeProcess(p->process, &code) && code == expected);
    REQUIRE(CloseHandle(p->device) && CloseHandle(p->process));
    REQUIRE(CloseHandle(p->ready) && CloseHandle(p->done));
    hex("VO exit=", code);
    note("\r\n");
}

static void step(DWORD c)
{
    post(c, 3);
    REQUIRE(WaitForSingleObject(peers[c].done, LIMIT_MS) == WAIT_OBJECT_0);
}

static void run(void)
{
    hex("VO r=", round_no);
    note("\r\n");
    if (!round_no) {
        /* No wait at all: also runs on the ordinary kernel. */
        void *p = page();
        done = CreateEventA(NULL, FALSE, FALSE, NULL);
        open_device(1);
        command(1);
        begin(1, EARLY, p);
        report(1);
        fault_here(p);
        REQUIRE(CloseHandle(device) && CloseHandle(done));
        return;
    }
    launch(1);
    switch (round_no) {
    case 1:
        launch(2);
        step(1);
        step(2);
        step(2);
        step(1);
        finish(1, 41);
        finish(2, 42);
        return;
    case 2:
        post(1, 5);             /* the first of two released calls faults */
        break;
    case 3:
        step(1);                /* the driver itself touches a freed page */
        step(1);
        break;
    case 4:
        REQUIRE(TerminateProcess(peers[1].process, 77));
        REQUIRE(WaitForSingleObject(peers[1].process, 0) == WAIT_TIMEOUT);
        post(1, 3);
        post(1, 5);
        REQUIRE(WaitForSingleObject(peers[1].done, 200) == WAIT_TIMEOUT);
        finish(1, 77);
        return;
    }
    finish(1, 41);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    DWORD n = lstrlenA(cmd), len = sizeof child_arg - 1;
    tls = TlsAlloc();
    REQUIRE(tls != TLS_OUT_OF_INDEXES);
    for (DWORD r = VO_FIRST; r <= VO_LAST; r++)
        for (DWORD c = 1; c <= 2; c++) {
            name(r, c);
            if (n >= len && !lstrcmpiA(cmd + n - len, child_arg)) {
                round_no = r;
                child_no = c;
                child();
            }
        }
    for (round_no = VO_FIRST; round_no <= VO_LAST; round_no++)
        run();
    note("VO DONE\r\n");
    ExitProcess(0);
}
