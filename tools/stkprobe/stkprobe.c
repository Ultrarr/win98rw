/* STKPROBE.EXE - what a program sees of its own stack overflow, on
 * Windows 98 and win98rw: which handler gets which exception, where the
 * stack is then, what the second overflow does, how the program ends.
 *
 * The probe starts itself once for each case ("/A", "/B"..). The child
 * writes what its handlers see into a file mapping; the parent prints it
 * when the child is gone.
 *
 * The log goes to the emulator's debug console (port E9h) and to
 * C:\STKPROBE.LOG (not with /T).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

struct ev { DWORD code, flags, npar, i0, i1, esp, eip, here, low; };
struct map { DWORD at, size, state, prot; };
#define NEV 10
#define NMAP 8
struct seen {
    DWORD base, top, low;               /* the reservation, FS:[4], FS:[8] */
    LONG n, caught, step, filter, armed;
    struct ev e[NEV];
    LONG nm[2];
    struct map m[2][NMAP];              /* the stack before and after the first overflow */
};
static struct seen *sh;
static int which, no_file, go_on, nest;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (!no_file) {
        HANDLE f = CreateFileA("C:\\STKPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n;
            SetFilePointer(f, 0, NULL, FILE_END);
            WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
            WriteFile(f, "\r\n", 2, &n, NULL);
            CloseHandle(f);
        }
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

/* uses up the stack, about 300 bytes at a time */
static int __attribute__((noinline)) dive(volatile int *up)
{
    volatile int here[64];
    here[0] = *up + 1;
    if (here[0] < 0)
        return 0;
    return dive(here) + here[0];
}
static void do_dive(void *p)
{
    volatile int z = 0;
    (void)p;
    dive(&z);
}

/* one step to 100h bytes above the reservation's end, without touching
 * what is between, then a push */
static void do_jump(void *p)
{
    (void)p;
    __asm__ volatile("movl %%esp, %%esi\n\tmovl %0, %%esp\n\tpushl $1\n\tmovl %%esi, %%esp"
                     :: "r"(sh->base + 0x100) : "esi", "memory");
}

/* ESP is no stack at all */
static void do_wild(void *p)
{
    (void)p;
    __asm__ volatile("movl %%esp, %%esi\n\tmovl $0x7F000000, %%esp\n\tpushl $1\n\tmovl %%esi, %%esp" ::: "esi", "memory");
}

/* guarded(body, arg, handler): body under a frame on the FS:[0] chain, as
 * a compiler's __try does; 1 when the handler took an exception */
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

static struct frame *volatile taking;

static void see(EXCEPTION_RECORD *r, CONTEXT *c)
{
    LONG n = sh->n++;
    if (n > 30)                         /* it goes round and round */
        ExitProcess(98);
    if (n >= NEV)
        return;
    struct ev *e = &sh->e[n];
    e->code = r->ExceptionCode;
    e->flags = r->ExceptionFlags;
    e->npar = r->NumberParameters;
    e->i0 = r->NumberParameters ? r->ExceptionInformation[0] : 0;
    e->i1 = r->NumberParameters > 1 ? r->ExceptionInformation[1] : 0;
    e->esp = c->Esp;
    e->eip = (DWORD)r->ExceptionAddress;
    e->here = (DWORD)__builtin_frame_address(0);
    __asm__ volatile("movl %%fs:8, %0" : "=r"(e->low));
}

static DWORD __cdecl handler(EXCEPTION_RECORD *r, struct frame *f, CONTEXT *c, void *d)
{
    (void)d;
    if (r->ExceptionFlags & 6)          /* unwinding */
        return ExceptionContinueSearch;
    see(r, c);
    if (go_on && sh->n < 9)
        return ExceptionContinueExecution;
    if (nest && sh->n < 3)              /* the handler runs out as well */
        do_dive(NULL);
    taking = f;
    RtlUnwind(f, NULL, r, NULL);        /* Windows 98 does not keep the registers */
    __asm__ volatile("movl %0, %%edx\n\tmovl 8(%%edx), %%esp\n\tmovl 12(%%edx), %%ebp\n\tjmp *16(%%edx)" :: "m"(taking) : "edx");
    __builtin_unreachable();
}

static LONG WINAPI filter(EXCEPTION_POINTERS *e)
{
    sh->filter++;
    see(e->ExceptionRecord, e->ContextRecord);
    return go_on && sh->n < 9 ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_EXECUTE_HANDLER;
}

static void look(int k)
{
    MEMORY_BASIC_INFORMATION mi = { 0 };
    DWORD a;
    if (!VirtualQuery(&mi, &mi, sizeof mi))
        return;
    sh->base = a = (DWORD)mi.AllocationBase;
    __asm__ volatile("movl %%fs:4, %0\n\tmovl %%fs:8, %1" : "=&r"(sh->top), "=r"(sh->low));
    while (sh->nm[k] < NMAP && VirtualQuery((void *)a, &mi, sizeof mi) && (DWORD)mi.AllocationBase == sh->base) {
        struct map *m = &sh->m[k][sh->nm[k]++];
        m->at = a;
        m->size = mi.RegionSize;
        m->state = mi.State;
        m->prot = mi.Protect;
        a += mi.RegionSize;
    }
}

/* The program guards its stack again, as Microsoft's C runtime does in
 * _resetstkoflw on Windows 98: no access to a page below ESP */
static void put_back(void)
{
    DWORD old;
    char here;
    if (VirtualProtect((void *)(((DWORD)&here & ~0xFFFu) - 0x1000), 0x1000, PAGE_NOACCESS, &old))
        sh->armed++;
}

static DWORD WINAPI work(LPVOID p)
{
    void (*body)(void *) = do_dive;
    (void)p;
    look(0);
    if (which == 'L' || which == 'M')
        return 55;
    switch (which) {
    case 'D': nest = 1; break;
    case 'E': body = do_jump; break;
    case 'F': body = do_wild; break;
    case 'G': SetUnhandledExceptionFilter(filter); do_dive(NULL); break;
    case 'H': go_on = 1; SetUnhandledExceptionFilter(filter); do_dive(NULL); break;
    case 'I': go_on = 1; break;
    case 'J': do_dive(NULL); break;
    case 'K': SetUnhandledExceptionFilter(filter); do_wild(NULL); break;
    }
    for (int i = 0; i < 3; i++) {
        sh->caught += guarded(body, NULL, handler);
        sh->step++;
        if (!i)
            look(1);
        if (which == 'C')
            put_back();
        go_on = 0;
    }
    return 55;
}

static const char *const names[] = { "caught three times", "the same in a second thread", "caught, protection put back",
    "the handler runs out too", "one long step", "ESP is no stack", "filter", "filter goes on",
    "handler goes on", "nobody takes it, second thread", "ESP is no stack, filter",
    "a thread with a stack of 64 KiB", "a thread with a stack of 3 MiB" };
#define CASES 13

/* what Windows 98 SE does; it gives a program that ends of a fault the
 * exit code -1 instead of the exception's */
static const struct { DWORD exit; LONG n, caught, filter; } want[CASES] = {
    { EXCEPTION_STACK_OVERFLOW, 1, 1, 0 }, { EXCEPTION_STACK_OVERFLOW, 1, 1, 0 }, { 55, 3, 3, 0 },
    { EXCEPTION_STACK_OVERFLOW, 1, 0, 0 }, { EXCEPTION_STACK_OVERFLOW, 0, 0, 0 },
    { EXCEPTION_STACK_OVERFLOW, 0, 0, 0 }, { EXCEPTION_STACK_OVERFLOW, 1, 0, 1 },
    { EXCEPTION_STACK_OVERFLOW, 1, 0, 1 }, { EXCEPTION_STACK_OVERFLOW, 1, 0, 0 },
    { EXCEPTION_STACK_OVERFLOW, 0, 0, 0 }, { EXCEPTION_STACK_OVERFLOW, 0, 0, 0 },
    { 55, 0, 0, 0 }, { 55, 0, 0, 0 } };

static int as_on_98(int n, DWORD code)
{
    if (sh->n != want[n].n || sh->caught != want[n].caught || sh->filter != want[n].filter ||
        (code != want[n].exit && !(want[n].exit != 55 && code == 0xFFFFFFFF)))
        return 0;
    for (LONG i = 0; i < sh->n; i++) {
        struct ev *e = &sh->e[i];
        /* a write near the end of the stack, with room for the handler */
        if (e->code != EXCEPTION_STACK_OVERFLOW || e->flags || e->npar != 2 || e->i0 != 1 ||
            e->i1 - sh->base - 0x10000 >= 0x2000 || e->low != sh->base + 0x10000)
            return 0;
    }
    /* 64 KiB below what the thread may use; at least the header's reserve */
    return sh->top - sh->base == (n == 12 ? 0x310000u : 0x210000u);
}

static int run(int n)
{
    char exe[MAX_PATH], line[MAX_PATH + 16], s[400];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    memset(sh, 0, sizeof *sh);
    GetModuleFileNameA(NULL, exe, sizeof exe);
    wsprintfA(line, "%s /%c", exe, 'A' + n);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        note("STKPROBE: CreateProcess failed");
        return 0;
    }
    DWORD w = WaitForSingleObject(pi.hProcess, 20000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (w)
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DWORD b = sh->base;
    wsprintfA(s, "STKPROBE: %c %s:%s exit %lx, %ld exceptions, %ld caught, %ld steps, filter %ld, armed %ld", 'A' + n, names[n],
              w ? " STILL RUNS" : "", code, sh->n, sh->caught, sh->step, sh->filter, sh->armed);
    note(s);
    wsprintfA(s, "  base %lx, fs:4 +%lx, fs:8 +%lx", b, sh->top - b, sh->low - b);
    note(s);
    for (int k = 0; k < 2; k++) {
        char *p = s + wsprintfA(s, k ? "  after: " : "  before:");
        for (LONG i = 0; i < sh->nm[k]; i++)
            p += wsprintfA(p, " +%lx:%lx %s %lx", sh->m[k][i].at - b, sh->m[k][i].size,
                           sh->m[k][i].state == MEM_COMMIT ? "commit" : "reserve", sh->m[k][i].prot);
        note(s);
    }
    for (LONG i = 0; i < sh->n && i < NEV; i++) {
        struct ev *e = &sh->e[i];
        wsprintfA(s, "  %lx flags %lx, %ld parameters %lx %lx (+%lx), eip %lx, esp +%lx, handler at +%lx, fs:8 +%lx", e->code, e->flags,
                  e->npar, e->i0, e->i1, e->i1 - b, e->eip, e->esp - b, e->here - b, e->low - b);
        note(s);
    }
    if (as_on_98(n, code))
        return 1;
    note("  not as on Windows 98 SE");
    return 0;
}

void __stdcall start(void)
{
    int only = 0, ok = 1;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (*c == '/') {
            if (c[1] == 'T')
                no_file = 1;
            else if (c[1] == 'O')
                only = c[2];
            else if (c[1] >= 'A' && c[1] < 'A' + CASES)
                which = c[1];
        }
    HANDLE map = CreateFileMappingA((HANDLE)-1, NULL, PAGE_READWRITE, 0, sizeof *sh, "STKPROBE");
    sh = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    if (which) {
        SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
        if (which == 'B' || which == 'J' || which == 'L' || which == 'M') {
            DWORD id, code = 0;
            HANDLE t = CreateThread(NULL, which == 'L' ? 0x10000 : which == 'M' ? 0x300000 : 0, work, NULL, 0, &id);
            WaitForSingleObject(t, INFINITE);
            GetExitCodeThread(t, &code);
            ExitProcess(code);
        }
        ExitProcess(work(NULL));
    }
    for (int i = 0; i < CASES; i++)
        if (!only || only == 'A' + i)
            ok &= run(i);
    note(ok ? "STKPROBE: PASS" : "STKPROBE: FAIL");
    note("STKPROBE: done");
    ExitProcess(!ok);
}
