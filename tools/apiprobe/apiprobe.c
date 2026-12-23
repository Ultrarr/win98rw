/* APIPROBE.EXE - what KERNEL32's and GDI32's less common calls answer, on
 * Windows 98 and win98rw: the exports that are stubs on Windows 98 too,
 * fibers, DOS device names, named pipe clients, VirtualQueryEx, colour
 * spaces, miter limits, .FOT files and others (docs/testing/win32.md,
 * "Less common exports"). Every line is
 *   API <group> <case>: <results>
 * and goes to C:\APIPROBE.LOG and to port E9h, the emulator's debug
 * console; with /T to port E9h alone. Lines that depend on the machine
 * start with INFO. With /C every API line is checked against apiref.h,
 * what Windows 98 SE logged (and for the known differences what win98rw
 * answers), ending "APIPROBE: PASS" or "APIPROBE: FAIL".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include "stubs.h"
#include "apiref.h"

static HANDLE log_file;
static int check, same, known, bad;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void __cdecl say(const char *fmt, ...)
{
    static char line[1100];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    wvsprintfA(line, fmt, ap);
    __builtin_va_end(ap);
    note(line);
    if (!check || line[3] != ' ' || line[0] != 'A')     /* "API " */
        return;
    for (unsigned i = 0; i < sizeof refs / sizeof refs[0]; i++) {
        if (refs[i].se && !lstrcmpA(refs[i].se, line)) {
            same++;
            return;
        }
        if (refs[i].ours && !lstrcmpA(refs[i].ours, line)) {
            known++;
            return;
        }
    }
    bad++;
    note("APIPROBE: the line above differs from Windows 98");
}

/* the last error after a call, "-" when it was not set. Never next to a call
 * in the arguments of one say(): their order is the compiler's */
static const char *err(void)
{
    static char b[4][16];
    static int k;
    DWORD e = GetLastError();
    char *p = b[k++ & 3];
    if (e == 0x5A5A)
        return "-";
    wsprintfA(p, "%lu", e);
    return p;
}
#define CLR SetLastError(0x5A5A)

static HMODULE k32, gdi;
static FARPROC need(HMODULE m, const char *n)
{
    FARPROC p = GetProcAddress(m, n);
    if (!p)
        say("API missing %s", n);
    return p;
}
#define K(ret, name, ...) ret (WINAPI *p##name)(__VA_ARGS__) = (void *)need(k32, #name)
#define G(ret, name, ...) ret (WINAPI *p##name)(__VA_ARGS__) = (void *)need(gdi, #name)

/* fn with 20 zero arguments: its answer, and how many it removed */
DWORD __cdecl call_zero(FARPROC fn, int *popped);
__asm__(".globl _call_zero\n"
        "_call_zero:\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    pushl %ebx\n"
        "    movl 8(%ebp), %eax\n"
        "    movl $20, %ecx\n"
        "1:  pushl $0\n"
        "    loop 1b\n"
        "    movl %esp, %ebx\n"
        "    call *%eax\n"
        "    movl %esp, %ecx\n"
        "    subl %ebx, %ecx\n"
        "    shrl $2, %ecx\n"
        "    movl 12(%ebp), %edx\n"
        "    movl %ecx, (%edx)\n"
        "    movl -4(%ebp), %ebx\n"
        "    movl %ebp, %esp\n"
        "    popl %ebp\n"
        "    ret\n");

static void stubs(HMODULE m, const char *const *t, int n)
{
    for (int i = 0; i < n; i++) {
        FARPROC p = GetProcAddress(m, t[i]);
        if (!p) {
            say("API stub %s: not exported", t[i]);
            continue;
        }
        int pop;
        CLR;
        DWORD r = call_zero(p, &pop);
        say("API stub %s: %ld %s args %d", t[i], r, err(), pop);
    }
}

/* -------------------------------------------------------------- fibers */
static void *fib_main, *fib_a, *fib_b;
static int fib_n;
static void (WINAPI *switch_to)(void *);
static VOID WINAPI fib_fn(void *arg)
{
    NT_TIB *t;
    __asm__("movl %%fs:0x18, %0" : "=r"(t));
    int here;
    for (;;) {
        void *data = *(void **)t->FiberData;
        say("API fiber runs: arg %lx data %d self %d on its stack %d seh end %d tls %lx err %s",
            (DWORD)arg, data == arg, t->FiberData == fib_a || t->FiberData == fib_b,
            (void *)&here < t->StackBase && (void *)&here >= t->StackLimit, (int)(t->ExceptionList != 0),
            (DWORD)TlsGetValue(5), "x");
        fib_n++;
        SetLastError(1000 + fib_n);
        switch_to(fib_main);
    }
}
static VOID WINAPI fib_ret(void *arg) { (void)arg; SetLastError(5); __asm__ volatile("" :: "a"(0x55)); }
static int fib_mode;
static DWORD WINAPI fib_thread(void *arg)
{
    K(void *, ConvertThreadToFiber, void *);
    K(void *, CreateFiber, DWORD, LPFIBER_START_ROUTINE, void *);
    K(void, DeleteFiber, void *);
    (void)arg;
    void *f = pConvertThreadToFiber(0);
    if (fib_mode == 0)
        switch_to(pCreateFiber(0, fib_ret, 0));     /* a fiber's function that returns ends the thread */
    if (fib_mode == 1)
        pDeleteFiber(f);                            /* so does deleting the running fiber */
    return 77;
}
static void fibers(void)
{
    K(void *, ConvertThreadToFiber, void *);
    K(void *, CreateFiber, DWORD, LPFIBER_START_ROUTINE, void *);
    K(void, DeleteFiber, void *);
    switch_to = (void *)need(k32, "SwitchToFiber");
    if (!pConvertThreadToFiber || !pCreateFiber || !pDeleteFiber || !switch_to)
        return;
    NT_TIB *t;
    __asm__("movl %%fs:0x18, %0" : "=r"(t));
    void *sb = t->StackBase, *sl = t->StackLimit;
    CLR;
    fib_main = pConvertThreadToFiber((void *)0x1234);
    say("API fiber convert: %d %s current %d data %lx", fib_main != 0, err(), t->FiberData == fib_main,
        *(DWORD *)fib_main);
    CLR;
    fib_a = pCreateFiber(0, fib_fn, (void *)0xAAAA);
    say("API fiber create: %d %s data %lx", fib_a != 0, err(), *(DWORD *)fib_a);
    fib_b = pCreateFiber(0x8000, fib_fn, (void *)0xBBBB);
    for (int i = 0; i < 4; i++) {
        SetLastError(7);
        switch_to(i & 1 ? fib_b : fib_a);
        say("API fiber back: %d err %s current %d stack %d", fib_n, err(), t->FiberData == fib_main,
            t->StackBase == sb && t->StackLimit == sl);
    }
    CLR;
    pDeleteFiber(fib_a);
    pDeleteFiber(fib_b);
    say("API fiber deleted: %s", err());
    for (fib_mode = 0; fib_mode < 2; fib_mode++) {
        DWORD id, code = 0;
        HANDLE h = CreateThread(0, 0, fib_thread, 0, 0, &id);
        DWORD w = WaitForSingleObject(h, 5000);
        GetExitCodeThread(h, &code);
        say("API fiber thread end %d: wait %lu code %lu", fib_mode, w, code);
        CloseHandle(h);
    }
}

/* -------------------------------------------------------------- memory */
static void memory(const char *child)
{
    K(SIZE_T, VirtualQueryEx, HANDLE, LPCVOID, PMEMORY_BASIC_INFORMATION, SIZE_T);
    K(BOOL, VirtualProtectEx, HANDLE, LPVOID, SIZE_T, DWORD, PDWORD);
    K(UINT, GetWriteWatch, DWORD, PVOID, SIZE_T, PVOID *, ULONG_PTR *, PULONG);
    K(UINT, ResetWriteWatch, LPVOID, SIZE_T);
    if (!pVirtualQueryEx || !pVirtualProtectEx || !pGetWriteWatch || !pResetWriteWatch)
        return;
    MEMORY_BASIC_INFORMATION a, b;
    DWORD old = 0;
    char *p = VirtualAlloc(0, 0x3000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CLR;
    SIZE_T n = pVirtualQueryEx(GetCurrentProcess(), p + 0x1000, &a, sizeof a);
    VirtualQuery(p + 0x1000, &b, sizeof b);
    say("API query self: %lu %s same %d", n, err(), a.BaseAddress == b.BaseAddress && a.RegionSize == b.RegionSize &&
        a.Protect == b.Protect && a.State == b.State && a.AllocationBase == b.AllocationBase);
    CLR;
    n = pVirtualQueryEx(GetCurrentProcess(), p, &a, 12);
    say("API query short: %lu %s", n, err());
    CLR;
    BOOL r = pVirtualProtectEx(GetCurrentProcess(), p + 0x1000, 0x1000, PAGE_READONLY, &old);
    VirtualQuery(p + 0x1000, &b, sizeof b);
    say("API protect self: %d %s old %lx now %lx size %lx", r != 0, err(), old, b.Protect, b.RegionSize);
    CLR;
    r = pVirtualProtectEx((HANDLE)0x7770, p, 0x1000, PAGE_READONLY, &old);
    say("API protect bad handle: %d %s", r, err());
    CLR;
    r = pVirtualProtectEx(GetCurrentProcess(), p, 0x1000, PAGE_READONLY, 0);
    say("API protect no old: %d %s", r != 0, err());
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char cmd[MAX_PATH + 8];
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    wsprintfA(cmd, "%s /WAIT", child);
    if (CreateProcessA(0, cmd, 0, 0, 0, CREATE_SUSPENDED, 0, 0, &si, &pi)) {
        CLR;
        n = pVirtualQueryEx(pi.hProcess, (void *)GetModuleHandleA(0), &a, sizeof a);
        VirtualQuery(GetModuleHandleA(0), &b, sizeof b);
        say("API query child: %lu %s base %d state %lx protect %d", n, err(), a.BaseAddress == b.BaseAddress, a.State,
            a.Protect == b.Protect);
        CLR;
        /* p is ours, not the child's */
        n = pVirtualQueryEx(pi.hProcess, (void *)0x20000000, &a, sizeof a);
        say("API query child free: %lu %s state %lx", n, err(), a.State);
        char *code = (char *)GetModuleHandleA(0) + 0x1000;
        CLR;
        r = pVirtualProtectEx(pi.hProcess, code, 0x1000, PAGE_EXECUTE_READWRITE, &old);
        DWORD e = GetLastError();
        SetLastError(e);
        const char *s = err();
        pVirtualQueryEx(pi.hProcess, code, &a, sizeof a);
        VirtualQuery(code, &b, sizeof b);
        say("API protect child: %d %s changed %d ours %d", r != 0, s, a.Protect != old, b.Protect == a.Protect);
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else
        say("API query child: not started %s", err());
    CLR;
    char *w = VirtualAlloc(0, 0x4000, MEM_RESERVE | MEM_COMMIT | 0x200000, PAGE_READWRITE);
    say("API watch alloc: %d %s", w != 0, err());
    if (!w)
        w = p;
    PVOID at[8];
    ULONG_PTR cnt = 8;
    ULONG gran = 0;
    CLR;
    UINT q = pGetWriteWatch(0, w, 0x3000, at, &cnt, &gran);
    say("API watch get: %d %s count %lu gran %lu", q, err(), (DWORD)cnt, gran);
    w[0x2000] = 1;
    cnt = 8;
    CLR;
    q = pGetWriteWatch(1, w, 0x3000, at, &cnt, &gran);
    say("API watch written: %d %s count %lu", q, err(), (DWORD)cnt);
    cnt = 8;
    q = pGetWriteWatch(0, w, 0x3000, at, &cnt, &gran);
    say("API watch again: %d count %lu", q, (DWORD)cnt);
    CLR;
    q = pResetWriteWatch(w, 0x3000);
    say("API watch reset: %d %s", q, err());
    w[0x1000] = w[0x2FFF] = w[0x3000] = 1;
    cnt = 1;
    q = pGetWriteWatch(0, w, 0x4000, at, &cnt, &gran);
    say("API watch room for one: %d count %lu page %lx", q, (DWORD)cnt, (DWORD)((char *)at[0] - w));
    cnt = 8;
    q = pGetWriteWatch(0, w + 0x1FFF, 2, at, &cnt, &gran);
    say("API watch two bytes: %d count %lu page %lx", q, (DWORD)cnt, (DWORD)((char *)at[0] - w));
    cnt = 8;
    q = pGetWriteWatch(0, w, 0x5000, at, &cnt, &gran);
    say("API watch past the end: %d count %lu", q, (DWORD)cnt);
    p[0x2000] = 1;
    cnt = 8;
    q = pGetWriteWatch(0, p, 0x3000, at, &cnt, &gran);
    say("API watch other memory: %d count %lu reset %d", q, (DWORD)cnt, pResetWriteWatch(p, 0x1000));
    cnt = 8;
    q = pGetWriteWatch(0, (void *)0x50000000, 0x1000, at, &cnt, &gran);
    say("API watch free memory: %d count %lu reset %d", q, (DWORD)cnt, pResetWriteWatch((void *)0x50000000, 0x1000));
    say("API watch no list: %d", pGetWriteWatch(0, w, 0x1000, 0, &cnt, &gran));
    /* committed later in a watched reservation */
    char *v = VirtualAlloc(0, 0x10000, MEM_RESERVE | 0x200000, PAGE_READWRITE);
    char *c = VirtualAlloc(v + 0x2000, 0x2000, MEM_COMMIT, PAGE_READWRITE);
    if (c)
        c[0x1000] = 1;
    cnt = 8;
    q = pGetWriteWatch(0, v, 0x10000, at, &cnt, &gran);
    say("API watch committed later: %d %d count %lu page %lx", v && c, q, (DWORD)cnt, (DWORD)((char *)at[0] - v));
    CLR;
    c = VirtualAlloc(v + 0x5000, 0x1000, MEM_COMMIT | 0x200000, PAGE_READWRITE);
    say("API watch in a commit: %d %s", c != 0, err());
    VirtualFree(v, 0, MEM_RELEASE);
    if (w != p)
        VirtualFree(w, 0, MEM_RELEASE);
    VirtualFree(p, 0, MEM_RELEASE);
}

/* ------------------------------------------------- processes and handles */
static void process(void)
{
    K(DWORD, GetProcessFlags, DWORD);
    K(DWORD, GetProductName, LPSTR, DWORD);
    K(UINT, GetErrorMode, void);
    K(BOOL, GetDaylightFlag, void);
    K(BOOL, SetDaylightFlag, BOOL);
    K(DWORD, GetHandleContext, HANDLE);
    K(BOOL, SetHandleContext, HANDLE, DWORD);
    K(BOOL, RequestDeviceWakeup, HANDLE);
    K(BOOL, CancelDeviceWakeupRequest, HANDLE);
    K(BOOL, GetDevicePowerState, HANDLE, BOOL *);
    K(DWORD, TlsAllocInternal, void);
    K(BOOL, TlsFreeInternal, DWORD);
    K(BOOL, InvalidateNLSCache, void);
    K(BOOL, ResetNLSUserInfoCache, void);
    K(BOOL, GetQueuedCompletionStatus, HANDLE, LPDWORD, LPDWORD, LPOVERLAPPED *, DWORD);
    K(BOOL, SetMessageWaitingIndicator, HANDLE, ULONG);
    K(DWORD, SetCriticalSectionSpinCount, LPCRITICAL_SECTION, DWORD);
    char b[64];
    if (pGetProcessFlags) {
        CLR;
        DWORD f = pGetProcessFlags(GetCurrentProcessId());
        say("API flags self: %lx %s", f, err());
        SetFileApisToOEM();
        say("API flags oem: %lx", pGetProcessFlags(GetCurrentProcessId()));
        SetFileApisToANSI();
        DWORD (WINAPI *svc)(DWORD, DWORD) = (void *)GetProcAddress(k32, "RegisterServiceProcess");
        if (svc) {
            svc(0, 1);
            say("API flags service: %lx", pGetProcessFlags(GetCurrentProcessId()));
            svc(0, 0);
        }
        AllocConsole();
        say("API flags console: %lx", pGetProcessFlags(GetCurrentProcessId()));
        FreeConsole();
        say("API flags console gone: %lx", pGetProcessFlags(GetCurrentProcessId()));
        CLR;
        f = pGetProcessFlags(0);
        say("API flags 0: %lx %s", f, err());
        CLR;
        f = pGetProcessFlags(12345);
        say("API flags bad: %lx %s", f, err());
    }
    if (pGetProductName) {
        static const int sz[] = { 64, 11, 10, 5, 0 };
        for (int i = 0; i < 5; i++) {
            memset(b, 0, sizeof b);
            lstrcpyA(b, "none");
            CLR;
            DWORD r = pGetProductName(b, sz[i]);
            say("API product %d: %lu %s [%s]", sz[i], r, err(), b);
        }
        CLR;
        DWORD r = pGetProductName(0, 64);
        say("API product null: %lu %s", r, err());
    }
    if (pGetErrorMode) {
        UINT was = SetErrorMode(0x8003);
        UINT g = pGetErrorMode();
        UINT back = SetErrorMode(was);
        say("API errormode: %x %x", g, back);
        SetErrorMode(0);
        g = pGetErrorMode();
        say("API errormode 0: %x", g);
        SetErrorMode(was);
    }
    if (pGetDaylightFlag && pSetDaylightFlag) {
        BOOL was = pGetDaylightFlag();
        CLR;
        BOOL r = pSetDaylightFlag(1);
        const char *e = err();
        BOOL g = pGetDaylightFlag();
        BOOL r2 = pSetDaylightFlag(0);
        say("API daylight: was %d set %d %s now %d back %d now %d", was, r, e, g, r2, pGetDaylightFlag());
        pSetDaylightFlag(was);
    }
    HANDLE f = CreateFileA("C:\\APIPROBE.TMP", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    HANDLE ev = CreateEventA(0, 0, 0, 0);
    HANDLE hs[3] = { f, ev, (HANDLE)0x7770 };
    static const char *const hn[3] = { "file", "event", "bad" };
    for (int i = 0; i < 3; i++) {
        if (pGetHandleContext && pSetHandleContext) {
            CLR;
            DWORD c = pGetHandleContext(hs[i]);
            const char *e = err();
            CLR;
            BOOL r = pSetHandleContext(hs[i], 0x1234567);
            const char *e2 = err();
            say("API context %s: %lx %s set %d %s now %lx", hn[i], c, e, r, e2, pGetHandleContext(hs[i]));
        }
        if (pRequestDeviceWakeup && pCancelDeviceWakeupRequest && pGetDevicePowerState) {
            BOOL on = 55;
            CLR;
            BOOL r = pGetDevicePowerState(hs[i], &on);
            say("API power %s: %d %s on %d", hn[i], r, err(), on);
            CLR;
            r = pRequestDeviceWakeup(hs[i]);
            say("API wakeup %s: %d %s", hn[i], r, err());
            CLR;
            r = pCancelDeviceWakeupRequest(hs[i]);
            say("API wakeup cancel %s: %d %s", hn[i], r, err());
        }
        if (pSetMessageWaitingIndicator) {
            CLR;
            BOOL r = pSetMessageWaitingIndicator(hs[i], 2);
            say("API waiting indicator %s: %d %s", hn[i], r, err());
        }
    }
    if (pGetHandleContext && pSetHandleContext) {
        HANDLE me = OpenProcess(PROCESS_ALL_ACCESS, 0, GetCurrentProcessId());
        CLR;
        BOOL r = pSetHandleContext(me, 0x1234567);
        const char *e = err();
        say("API context process: set %d %s now %lx", r, e, pGetHandleContext(me));
        CloseHandle(me);
    }
    CloseHandle(ev);
    CloseHandle(f);
    DeleteFileA("C:\\APIPROBE.TMP");
    if (pTlsAllocInternal && pTlsFreeInternal) {
        DWORD a = TlsAlloc(), i = pTlsAllocInternal(), c = pTlsAllocInternal();
        CLR;
        BOOL r = pTlsFreeInternal(i);
        say("INFO tls: ordinary %lu internal %lu %lu", a, i, c);
        const char *e = err();
        say("API tls: distinct %d next %d free %d %s value %d", i != a, i != c, r, e, TlsSetValue(c, (void *)5) && TlsGetValue(c) == (void *)5);
        pTlsFreeInternal(c);
        TlsFree(a);
    }
    if (pInvalidateNLSCache && pResetNLSUserInfoCache)
        say("API nls cache: %d %d", pInvalidateNLSCache(), pResetNLSUserInfoCache());
    if (pGetQueuedCompletionStatus) {
        DWORD n = 1, k = 2;
        LPOVERLAPPED o = (void *)3;
        CLR;
        BOOL r = pGetQueuedCompletionStatus((HANDLE)0x7770, &n, &k, &o, 10);
        say("API completion port: %d %s %lu %lu %lx", r, err(), n, k, (DWORD)o);
    }
    if (pSetCriticalSectionSpinCount) {
        CRITICAL_SECTION cs;
        InitializeCriticalSection(&cs);
        CLR;
        DWORD r = pSetCriticalSectionSpinCount(&cs, 100);
        say("API spin: %lu %s", r, err());
        r = pSetCriticalSectionSpinCount(&cs, 0);
        say("API spin again: %lu", r);
    }
    static const DWORD st[] = { 0, 1, 0x102, 0x103, 0x80000005, 0xC0000001, 0xC0000002, 0xC0000005, 0xC0000008, 0xC000000D,
                                0xC000000F, 0xC0000011, 0xC0000017, 0xC0000022, 0xC0000023, 0xC0000034, 0xC0000035,
                                0xC000003A, 0xC0000043, 0xC00000BA, 0xC00000BB, 0xC0000120, 0xC0001234, 5 };
    K(DWORD, K32_RtlNtStatusToDosError, DWORD);
    if (pK32_RtlNtStatusToDosError)
        for (unsigned i = 0; i < sizeof st / sizeof st[0]; i++)
            say("API status %08lx: %lu", st[i], pK32_RtlNtStatusToDosError(st[i]));
    K(DWORD, MapHModuleLS, HMODULE);
    K(HMODULE, MapHModuleSL, WORD);
    if (pMapHModuleLS && pMapHModuleSL) {
        DWORD me = pMapHModuleLS(GetModuleHandleA(0)), z = pMapHModuleLS(0), kk = pMapHModuleLS(k32);
        say("API hmodule: 16 bits %d zero %d kernel %d back %d zero back %d bad %lx %lx", (int)(me && me < 0x10000), z == me,
            (int)(kk && kk != me && kk < 0x10000), pMapHModuleSL((WORD)me) == GetModuleHandleA(0),
            pMapHModuleSL(0) == GetModuleHandleA(0), pMapHModuleLS((HMODULE)0x12340000), (DWORD)pMapHModuleSL(0x1234));
        /* the same for thunk code: EAX in and out */
        static const char *const fn[] = { "MapHInstLS", "MapHInstLS_PN", "MapHInstSL", "MapHInstSL_PN" };
        const DWORD base = (DWORD)GetModuleHandleA(0), in[] = { base, 0, me, 0x1234, 0x12340000, 0xABCD0000 | me };
        for (int f = 0; f < 4; f++) {
            FARPROC p = need(k32, fn[f]);
            for (int i = 0; p && i < 6; i++) {
                DWORD a = in[i];
                if (f < 2 ? i == 5 : !i)
                    continue;           /* not what it is for */
                __asm__ volatile("call *%1" : "+a"(a) : "r"(p) : "ecx", "edx", "memory", "cc");
                say("API %s %d: %s", fn[f], i, a == base ? "module" : a == me ? "16 bits" : a == in[i] ? "as it was" : a ? "other" : "0");
            }
        }
    }
}

/* --------------------------------------------------------------- files */
static void files(void)
{
    K(BOOL, CreateDirectoryExA, LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES);
    K(BOOL, DefineDosDeviceA, DWORD, LPCSTR, LPCSTR);
    K(DWORD, QueryDosDeviceA, LPCSTR, LPSTR, DWORD);
    K(BOOL, ReadFileEx, HANDLE, LPVOID, DWORD, LPOVERLAPPED, LPOVERLAPPED_COMPLETION_ROUTINE);
    K(BOOL, WriteFileEx, HANDLE, LPCVOID, DWORD, LPOVERLAPPED, LPOVERLAPPED_COMPLETION_ROUTINE);
    static char b[MAX_PATH];            /* with 1024 and more QueryDosDevice fails */
    if (pCreateDirectoryExA) {
        say("INFO files start");
        CreateDirectoryA("C:\\APITPL", 0);
        CLR;
        BOOL r = pCreateDirectoryExA("C:\\APITPL", "C:\\APINEW", 0);
        say("API direx plain: %d %s", r, err());
        RemoveDirectoryA("C:\\APINEW");
        SetFileAttributesA("C:\\APITPL", FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_READONLY);
        CLR;
        r = pCreateDirectoryExA("C:\\APITPL", "C:\\APINEW", 0);
        const char *e = err();
        say("API direx: %d %s attr %lx", r, e, GetFileAttributesA("C:\\APINEW"));
        CLR;
        r = pCreateDirectoryExA("C:\\APITPL", "C:\\APINEW", 0);
        say("API direx exists: %d %s", r, err());
        SetFileAttributesA("C:\\APINEW", 0);
        RemoveDirectoryA("C:\\APINEW");
        CLR;
        r = pCreateDirectoryExA("C:\\APINONE", "C:\\APINEW", 0);
        e = err();
        say("API direx no template: %d %s attr %lx", r, e, GetFileAttributesA("C:\\APINEW"));
        RemoveDirectoryA("C:\\APINEW");
        CLR;
        r = pCreateDirectoryExA("C:\\AUTOEXEC.BAT", "C:\\APINEW", 0);
        say("API direx file template: %d %s", r, err());
        RemoveDirectoryA("C:\\APINEW");
        CLR;
        r = pCreateDirectoryExA("C:\\APITPL", 0, 0);
        say("API direx no name: %d %s", r, err());
        CLR;
        r = pCreateDirectoryExA(0, "C:\\APINEW", 0);
        say("API direx null template: %d %s", r, err());
        SetFileAttributesA("C:\\APITPL", 0);
        RemoveDirectoryA("C:\\APITPL");
        RemoveDirectoryA("C:\\APINEW");
    }
    if (pQueryDosDeviceA) {
        static const char *const q[] = { "C:", "c:", "A:", "Q:", "NUL", "CON", "COM1", "LPT1", "PRN", "nosuch", "C:\\", "" };
        for (unsigned i = 0; i < sizeof q / sizeof q[0]; i++) {
            memset(b, 0, 64);
            CLR;
            DWORD n = pQueryDosDeviceA(q[i], b, sizeof b);
            say("%s dosdev query %s: %lu %s [%s] end %d", i == 6 || i == 7 || i == 2 ? "INFO" : "API", q[i], n, err(), b,
                n && !b[n - 1] ? n > 1 && !b[n - 2] : -1);
        }
        CLR;
        DWORD n = pQueryDosDeviceA("C:", b, 2);
        say("API dosdev short: %lu %s", n, err());
        CLR;
        n = pQueryDosDeviceA(0, b, 4);
        say("API dosdev list short: %lu %s", n, err());
        CLR;
        n = pQueryDosDeviceA(0, b, sizeof b);
        say("API dosdev list: %d %s", n != 0, err());
        for (char *p = b; n && *p && p < b + n; p += lstrlenA(p) + 1)
            say("INFO dosdev name %s", p);
    }
    if (pDefineDosDeviceA && pQueryDosDeviceA) {
        DWORD n;
        CreateDirectoryA("C:\\APISUB", 0);
        CLR;
        BOOL r = pDefineDosDeviceA(0, "Q:", "C:\\APISUB");
        say("API dosdev define: %d %s", r, err());
        memset(b, 0, 64);
        CLR;
        n = pQueryDosDeviceA("Q:", b, sizeof b);
        const char *e = err();
        say("API dosdev defined: %lu %s [%s] type %u attr %lx", n, e, b, GetDriveTypeA("Q:\\"), GetFileAttributesA("Q:\\"));
        HANDLE h = CreateFileA("Q:\\X.TXT", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
        CloseHandle(h);
        say("API dosdev file: %d there %d drives %d", h != INVALID_HANDLE_VALUE, GetFileAttributesA("C:\\APISUB\\X.TXT") != ~0u,
            (int)(GetLogicalDrives() >> 16 & 1));
        CLR;
        r = pDefineDosDeviceA(0, "Q:", "C:\\WINDOWS");
        say("API dosdev define again: %d %s", r, err());
        memset(b, 0, 64);
        n = pQueryDosDeviceA("Q:", b, sizeof b);
        say("API dosdev defined again: %lu [%s] [%s]", n, b, b + lstrlenA(b) + 1);
        CLR;
        r = pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", 0);
        say("API dosdev remove: %d %s", r, err());
        memset(b, 0, 64);
        n = pQueryDosDeviceA("Q:", b, sizeof b);
        say("API dosdev removed: %lu [%s] drives %d", n, b, (int)(GetLogicalDrives() >> 16 & 1));
        CLR;
        r = pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", 0);
        say("API dosdev remove again: %d %s", r, err());
        CLR;
        r = pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", 0);
        say("API dosdev remove none: %d %s", r, err());
        CLR;
        r = pDefineDosDeviceA(DDD_RAW_TARGET_PATH, "Q:", "\\Device\\X");
        say("API dosdev raw: %d %s", r, err());
        pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", 0);
        CLR;
        r = pDefineDosDeviceA(0, "APIDEV", "C:\\APISUB");
        say("API dosdev name: %d %s", r, err());
        pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "APIDEV", 0);
        CLR;
        r = pDefineDosDeviceA(0, "Q:", "C:\\NOSUCH");
        say("API dosdev no target: %d %s", r, err());
        pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", 0);
        CLR;
        r = pDefineDosDeviceA(DDD_REMOVE_DEFINITION, "C:", 0);
        e = err();
        say("API dosdev remove C: %d %s attr %d", r, e, GetFileAttributesA("C:\\APISUB") != ~0u);
        DeleteFileA("C:\\APISUB\\X.TXT");
        RemoveDirectoryA("C:\\APISUB");
    }
    if (pReadFileEx && pWriteFileEx) {
        OVERLAPPED o;
        for (int k = 0; k < 2; k++) {
            HANDLE f = CreateFileA("C:\\APIPROBE.TMP", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                                   k ? FILE_FLAG_OVERLAPPED : 0, 0);
            memset(&o, 0, sizeof o);
            CLR;
            BOOL r = pWriteFileEx(f, "abc", 3, &o, (LPOVERLAPPED_COMPLETION_ROUTINE)0x1000);
            say("API ex write %d: %d %s", k, r, err());
            CLR;
            r = pReadFileEx(f, b, 3, &o, (LPOVERLAPPED_COMPLETION_ROUTINE)0x1000);
            say("API ex read %d: %d %s", k, r, err());
            CloseHandle(f);
        }
        DeleteFileA("C:\\APIPROBE.TMP");
    }
}

/* --------------------------------------------------------------- pipes */
static void pipes(void)
{
    K(BOOL, CallNamedPipeA, LPCSTR, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, DWORD);
    K(BOOL, WaitNamedPipeA, LPCSTR, DWORD);
    K(BOOL, GetNamedPipeInfo, HANDLE, LPDWORD, LPDWORD, LPDWORD, LPDWORD);
    K(BOOL, GetNamedPipeHandleStateA, HANDLE, LPDWORD, LPDWORD, LPDWORD, LPDWORD, LPSTR, DWORD);
    K(BOOL, SetNamedPipeHandleState, HANDLE, LPDWORD, LPDWORD, LPDWORD);
    K(BOOL, TransactNamedPipe, HANDLE, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
    if (!pCallNamedPipeA || !pWaitNamedPipeA || !pGetNamedPipeInfo || !pGetNamedPipeHandleStateA || !pSetNamedPipeHandleState ||
        !pTransactNamedPipe)
        return;
    static const char *const names[] = { "\\\\.\\pipe\\apiprobe", "\\\\NOHOST\\pipe\\apiprobe", "C:\\pipe\\x", "pipe", "" };
    char b[64];
    for (int i = 0; i < 5; i++) {
        DWORD n = 0;
        CLR;
        HANDLE h = CreateFileA(names[i], GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
        const char *e0 = err();
        CLR;
        BOOL r = pWaitNamedPipeA(names[i], 10);
        const char *e = err();
        say("API pipe %d: open %d %s wait %d %s", i, h != INVALID_HANDLE_VALUE, e0, r, e);
        if (i > 1)
            continue;                   /* Windows 98 never returns from these */
        CLR;
        BOOL c = pCallNamedPipeA(names[i], "x", 1, b, sizeof b, &n, 10);
        say("API pipe call %d: %d %s", i, c, err());
    }
    HANDLE rd = 0, wr = 0, f;
    CreatePipe(&rd, &wr, 0, 0);
    f = CreateFileA("C:\\APIPROBE.TMP", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    HANDLE hs[3] = { rd, wr, f };
    for (int i = 0; i < 3; i++) {
        DWORD v[5] = { 99, 99, 99, 99, 99 };
        CLR;
        BOOL r = pGetNamedPipeInfo(hs[i], &v[0], &v[1], &v[2], &v[3]);
        say("API pipe info %d: %d %s %lu %lu %lu %lu", i, r, err(), v[0], v[1], v[2], v[3]);
        v[0] = v[1] = 99;
        CLR;
        r = pGetNamedPipeHandleStateA(hs[i], &v[0], &v[1], 0, 0, 0, 0);
        say("API pipe state %d: %d %s %lu %lu", i, r, err(), v[0], v[1]);
        CLR;
        v[2] = v[3] = 99;
        r = pGetNamedPipeHandleStateA(hs[i], &v[0], &v[1], &v[2], &v[3], b, sizeof b);
        say("API pipe state all %d: %d %s %lu %lu", i, r, err(), v[2], v[3]);
        DWORD m = PIPE_NOWAIT;
        CLR;
        r = pSetNamedPipeHandleState(hs[i], &m, 0, 0);
        say("API pipe set %d: %d %s", i, r, err());
        if (i == 0) {
            DWORD n = 99;
            if (r) {
                CLR;
                r = ReadFile(rd, b, 4, &n, 0);
                say("API pipe nowait read: %d %s %lu", r, err(), n);
            }
        }
        pGetNamedPipeHandleStateA(hs[i], &v[0], 0, 0, 0, 0, 0);
        m = PIPE_READMODE_MESSAGE;
        CLR;
        r = pSetNamedPipeHandleState(hs[i], &m, 0, 0);
        say("API pipe message %d: %d %s was %lu", i, r, err(), v[0]);
        m = 0;
        pSetNamedPipeHandleState(hs[i], &m, 0, 0);
        CLR;
        r = pTransactNamedPipe(hs[i], "x", 1, b, 1, &m, 0);
        say("API pipe transact %d: %d %s", i, r, err());
    }
    CloseHandle(rd);
    CloseHandle(wr);
    CloseHandle(f);
    DeleteFileA("C:\\APIPROBE.TMP");
}

/* -------------------------------------------------------- system settings */
static void settings(void)
{
    K(BOOL, SetComputerNameA, LPCSTR);
    K(BOOL, SetSystemTime, const SYSTEMTIME *);
    K(BOOL, SetCalendarInfoA, LCID, DWORD, DWORD, LPCSTR);
    K(int, GetCalendarInfoA, LCID, DWORD, DWORD, LPSTR, int, LPDWORD);
    char was[64], b[64];
    if (pSetComputerNameA) {
        DWORD n = sizeof was;
        was[0] = 0;
        GetComputerNameA(was, &n);
        say("INFO computer name [%s]", was);
        static const char *const nm[] = { "APITEST", "lower", "SIXTEENCHARACTER", "FIFTEENCHARACTE", "A B", "A*B", "A.B", "-A", "" };
        for (unsigned i = 0; i < sizeof nm / sizeof nm[0]; i++) {
            CLR;
            BOOL r = pSetComputerNameA(nm[i]);
            const char *e = err();
            n = sizeof b;
            GetComputerNameA(b, &n);
            char reg[64] = "", act[64] = "";
            HKEY k;
            DWORD z = sizeof reg;
            if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\ComputerName\\ComputerName", 0, KEY_READ, &k)) {
                RegQueryValueExA(k, "ComputerName", 0, 0, (BYTE *)reg, &z);
                RegCloseKey(k);
            }
            z = sizeof act;
            if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\VxD\\VNETSUP", 0, KEY_READ, &k)) {
                RegQueryValueExA(k, "ComputerName", 0, 0, (BYTE *)act, &z);
                RegCloseKey(k);
            }
            say("API computer [%s]: %d %s now %s registry [%s]", nm[i], r, e, !lstrcmpA(b, was) ? "old" : b, reg);
            say("INFO vnetsup [%s]", act);
        }
        CLR;
        BOOL none = pSetComputerNameA(0);
        say("API computer null: %d %s", none, err());
        pSetComputerNameA(was);
    }
    if (pSetSystemTime) {
        SYSTEMTIME s0, l0, s, l;
        GetSystemTime(&s0);
        GetLocalTime(&l0);
        s = s0;
        s.wYear = 1999, s.wMonth = 3, s.wDay = 17, s.wHour = 15, s.wMinute = 20, s.wSecond = 10, s.wMilliseconds = 0;
        CLR;
        BOOL r = pSetSystemTime(&s);
        const char *e = err();
        GetSystemTime(&s);
        GetLocalTime(&l);
        say("API systemtime: %d %s %d-%d-%d %d:%d dow %d", r, e, s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wDayOfWeek);
        say("INFO local then %d-%d-%d %d:%d", l.wYear, l.wMonth, l.wDay, l.wHour, l.wMinute);
        s = s0;
        s.wMonth = 13;
        CLR;
        r = pSetSystemTime(&s);
        say("API systemtime month 13: %d %s", r, err());
        s = s0;
        s.wHour = 25;
        CLR;
        r = pSetSystemTime(&s);
        say("API systemtime hour 25: %d %s", r, err());
        s = s0;
        s.wYear = 1970;
        CLR;
        r = pSetSystemTime(&s);
        say("API systemtime 1970: %d %s", r, err());
        SetLocalTime(&l0);
    }
    if (pSetCalendarInfoA && pGetCalendarInfoA) {
        static const struct { LCID l; DWORD cal, type; const char *v; } c[] = {
            { LOCALE_USER_DEFAULT, 1, 0x30, "2035" }, { LOCALE_USER_DEFAULT, 1, 0x30, "99" }, { LOCALE_USER_DEFAULT, 1, 0x30, "1950" },
            { LOCALE_USER_DEFAULT, 1, 0x30, "10000" }, { LOCALE_USER_DEFAULT, 1, 0x30, "abc" }, { LOCALE_USER_DEFAULT, 1, 0x30, "" },
            { LOCALE_USER_DEFAULT, 1, 2, "Name" }, { LOCALE_USER_DEFAULT, 77, 0x30, "2035" },
            { LOCALE_SYSTEM_DEFAULT, 1, 0x30, "2036" }, { 0x9999, 1, 0x30, "2035" }, { LOCALE_USER_DEFAULT, 2, 0x30, "2040" },
        };
        for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
            DWORD v = 0;
            CLR;
            BOOL r = pSetCalendarInfoA(c[i].l, c[i].cal, c[i].type, c[i].v);
            const char *e = err();
            b[0] = 0;
            pGetCalendarInfoA(LOCALE_USER_DEFAULT, 1, 0x30, b, sizeof b, 0);
            pGetCalendarInfoA(LOCALE_USER_DEFAULT, 1, 0x30 | 0x20000000, 0, 0, &v);
            say("API calendar set %d: %d %s now %s %lu", i, r, e, b, v);
        }
        pSetCalendarInfoA(LOCALE_USER_DEFAULT, 1, 0x30, "2029");
        HKEY k;
        if (!RegOpenKeyExA(HKEY_CURRENT_USER, "Control Panel\\International\\Calendars\\TwoDigitYearMax", 0, KEY_READ, &k)) {
            for (DWORD i = 0; i < 20; i++) {
                char vn[64];
                DWORD nn = sizeof vn, z = sizeof b, ty = 0;
                memset(b, 0, sizeof b);
                if (RegEnumValueA(k, i, vn, &nn, 0, &ty, (BYTE *)b, &z))
                    break;
                say("INFO calendar registry %s type %lu [%s]", vn, ty, b);
            }
            RegCloseKey(k);
        } else
            say("INFO calendar registry none");
    }
}

/* ----------------------------------------------------------------- GDI */
static int CALLBACK icm_enum(LPSTR name, LPARAM lp)
{
    (*(int *)lp)++;
    say("INFO icm profile %s", name);
    return 1;
}
static void colours(HDC dc, const char *what)
{
    G(HANDLE, CreateColorSpaceA, LPLOGCOLORSPACEA);
    G(BOOL, DeleteColorSpace, HANDLE);
    G(HANDLE, GetColorSpace, HDC);
    G(HANDLE, SetColorSpace, HDC, HANDLE);
    G(BOOL, GetLogColorSpaceA, HANDLE, LPLOGCOLORSPACEA, DWORD);
    G(int, SetICMMode, HDC, int);
    G(BOOL, CheckColorsInGamut, HDC, LPVOID, LPVOID, DWORD);
    G(BOOL, ColorMatchToTarget, HDC, HDC, DWORD);
    G(BOOL, ColorCorrectPalette, HDC, HPALETTE, DWORD, DWORD);
    G(BOOL, GetICMProfileA, HDC, LPDWORD, LPSTR);
    G(BOOL, SetICMProfileA, HDC, LPSTR);
    G(int, EnumICMProfilesA, HDC, ICMENUMPROCA, LPARAM);
    if (!pCreateColorSpaceA || !pDeleteColorSpace || !pGetColorSpace || !pSetColorSpace || !pGetLogColorSpaceA || !pSetICMMode ||
        !pCheckColorsInGamut || !pColorMatchToTarget || !pColorCorrectPalette || !pGetICMProfileA || !pSetICMProfileA || !pEnumICMProfilesA)
        return;
    LOGCOLORSPACEA l, g;
    HANDLE def, h;
    CLR;
    def = pGetColorSpace(dc);
    const char *e = err();
    say("API %s space default: %d %s type %lu", what, def != 0, e, GetObjectType(def));
    memset(&g, 0, sizeof g);
    CLR;
    BOOL r = pGetLogColorSpaceA(def, &g, sizeof g) != 0;
    say("API %s space default log: %d %s sig %lx ver %lx size %lu cs %lx intent %ld red %lx %lx %lx gamma %lx [%s]", what, r, err(),
        g.lcsSignature, g.lcsVersion, g.lcsSize, g.lcsCSType, g.lcsIntent, g.lcsEndpoints.ciexyzRed.ciexyzX,
        g.lcsEndpoints.ciexyzRed.ciexyzY, g.lcsEndpoints.ciexyzRed.ciexyzZ, g.lcsGammaRed, g.lcsFilename);
    say("API %s space default log rest: %lx %lx %lx %lx %lx %lx %lx %lx", what, g.lcsEndpoints.ciexyzGreen.ciexyzX,
        g.lcsEndpoints.ciexyzGreen.ciexyzY, g.lcsEndpoints.ciexyzGreen.ciexyzZ, g.lcsEndpoints.ciexyzBlue.ciexyzX,
        g.lcsEndpoints.ciexyzBlue.ciexyzY, g.lcsEndpoints.ciexyzBlue.ciexyzZ, g.lcsGammaGreen, g.lcsGammaBlue);
    memset(&l, 0, sizeof l);
    l.lcsSignature = 0x50534F43;               /* LCS_SIGNATURE */
    l.lcsVersion = 0x400;
    l.lcsSize = sizeof l;
    l.lcsCSType = LCS_CALIBRATED_RGB;
    l.lcsIntent = LCS_GM_IMAGES;
    l.lcsEndpoints.ciexyzRed.ciexyzX = 0x1A2B3C;
    l.lcsGammaRed = l.lcsGammaGreen = l.lcsGammaBlue = 0x23333;
    CLR;
    h = pCreateColorSpaceA(&l);
    e = err();
    say("API %s space create: %d %s type %lu", what, h != 0, e, GetObjectType(h));
    static const DWORD sz[] = { sizeof(LOGCOLORSPACEA), sizeof(LOGCOLORSPACEA) - 4, 40, 0 };
    for (int i = 0; i < 4; i++) {
        memset(&g, 0, sizeof g);
        CLR;
        r = pGetLogColorSpaceA(h, &g, sz[i]) != 0;
        say("API %s space log %lu: %d %s cs %lx red %lx gamma %lx", what, sz[i], r, err(), g.lcsCSType,
            g.lcsEndpoints.ciexyzRed.ciexyzX, g.lcsGammaRed);
    }
    CLR;
    int i = GetObjectA(h, sizeof g, &g);
    say("API %s space getobject: %d %s", what, i, err());
    CLR;
    HANDLE o = pSetColorSpace(dc, h);
    e = err();
    say("API %s space select: %d %s now %d", what, o == def, e, pGetColorSpace(dc) == h);
    CLR;
    r = pDeleteColorSpace(h);
    e = err();
    say("API %s space delete selected: %d %s type %lu", what, r, e, GetObjectType(h));
    o = pSetColorSpace(dc, def);
    say("API %s space select back: %d", what, o == h);
    CLR;
    r = pDeleteColorSpace(h);
    e = err();
    say("API %s space delete: %d %s type %lu", what, r, e, GetObjectType(h));
    CLR;
    r = pDeleteColorSpace(h);
    say("API %s space delete again: %d %s", what, r, err());
    h = pCreateColorSpaceA(&l);
    CLR;
    r = DeleteObject(h);
    say("API %s space DeleteObject: %d %s", what, r, err());
    CLR;
    r = pDeleteColorSpace(def);
    say("API %s space delete default: %d %s", what, r, err());
    CLR;
    o = SelectObject(dc, def);
    say("API %s space SelectObject: %d %s", what, o != 0, err());
    CLR;
    o = pSetColorSpace(dc, (HANDLE)GetStockObject(WHITE_BRUSH));
    say("API %s space select brush: %d %s", what, o != 0, err());
    static const struct { const char *n; int off; DWORD v; } badl[] = {
        { "signature", 0, 0 }, { "version", 4, 0x300 }, { "size", 8, 100 }, { "size big", 8, 1000 }, { "type", 12, 7 },
        { "type sRGB", 12, 0x73524742 }, { "type windows", 12, 0x57696E20 }, { "intent", 16, 3 }, { "intent 16", 16, 16 }, { "intent 0", 16, 0 }, { "intent 1", 16, 1 }, { "intent 2", 16, 2 }, { "intent 8", 16, 8 }, { "gamma 0", 56, 0 },
    };
    for (unsigned i = 0; i < sizeof badl / sizeof badl[0]; i++) {
        g = l;
        *(DWORD *)((char *)&g + badl[i].off) = badl[i].v;
        CLR;
        h = pCreateColorSpaceA(&g);
        say("API %s space bad %s: %d %s", what, badl[i].n, h != 0, err());
        if (h)
            pDeleteColorSpace(h);
    }
    g = l;
    lstrcpyA(g.lcsFilename, "nosuch.icm");
    CLR;
    h = pCreateColorSpaceA(&g);
    say("API %s space no file: %d %s", what, h != 0, err());
    if (h)
        pDeleteColorSpace(h);
    static const int modes[] = { 3, 2, 3, 4, 3, 1, 3, 0, 9 };
    for (int i = 0; i < 9; i++) {
        CLR;
        int m = pSetICMMode(dc, modes[i]);
        say("API %s icm mode %d %d: %d %s", what, i, modes[i], m, err());
    }
    pSetICMMode(dc, 1);
    RGBTRIPLE t[2] = { { 10, 20, 30 }, { 255, 0, 255 } };
    BYTE out[4] = { 9, 9, 9, 9 };
    for (int on = 0; on < 2; on++) {
        pSetICMMode(dc, on ? 2 : 1);
        CLR;
        r = pCheckColorsInGamut(dc, t, out, 2);
        say("API %s gamut %d: %d %s %d %d %d", what, on, r, err(), out[0], out[1], out[2]);
        CLR;
        r = pColorMatchToTarget(dc, dc, 1);
        say("API %s match %d: %d %s", what, on, r, err());
        pColorMatchToTarget(dc, dc, 2);
        LOGPALETTE lp = { 0x300, 1, { { 1, 2, 3, 0 } } };
        HPALETTE pal = CreatePalette(&lp);
        CLR;
        r = pColorCorrectPalette(dc, pal, 0, 1);
        say("API %s correct palette %d: %d %s", what, on, r, err());
        DeleteObject(pal);
        COLORREF c = SetPixel(dc, 0, 0, RGB(200, 100, 48));
        say("INFO %s icm pixel %d: %lx", what, on, c);
    }
    pSetICMMode(dc, 1);
    char b[MAX_PATH];
    static const DWORD ps[] = { MAX_PATH, 5, 0 };
    for (int i = 0; i < 3; i++) {
        DWORD n = ps[i];
        b[0] = 0;
        CLR;
        r = pGetICMProfileA(dc, &n, b);
        say("API %s profile %lu: %d %s need %lu [%s]", what, ps[i], r, err(), n, b);
    }
    DWORD n = 0;
    CLR;
    r = pGetICMProfileA(dc, &n, 0);
    say("API %s profile null: %d %s need %lu", what, r, err(), n);
    CLR;
    r = pSetICMProfileA(dc, "C:\\nosuch.icm");
    say("API %s profile set none: %d %s", what, r, err());
    CLR;
    r = pSetICMProfileA(dc, "C:\\WINDOWS\\SYSTEM\\COLOR\\sRGB Color Space Profile.icm");
    say("API %s profile set srgb: %d %s", what, r, err());
    static BYTE prof[256];
    for (int i = 0; i < 2; i++) {
        memset(prof, 0, sizeof prof);
        if (i) {                        /* an ICC header, no tags */
            prof[2] = 1;
            prof[8] = 2;
            *(DWORD *)(prof + 12) = 0x72746E6D;     /* mntr */
            *(DWORD *)(prof + 16) = 0x20424752;     /* RGB */
            *(DWORD *)(prof + 20) = 0x205A5958;     /* XYZ */
            *(DWORD *)(prof + 36) = 0x70736361;     /* acsp */
        }
        HANDLE f = CreateFileA("C:\\APIP.ICM", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
        WriteFile(f, prof, sizeof prof, &n, 0);
        CloseHandle(f);
        CLR;
        r = pSetICMProfileA(dc, "C:\\APIP.ICM");
        const char *e1 = err();
        n = sizeof b;
        b[0] = 0;
        pGetICMProfileA(dc, &n, b);
        say("API %s profile set file %d: %d %s now [%s]", what, i, r, e1, b);
    }
    DeleteFileA("C:\\APIP.ICM");
    int k = 0;
    CLR;
    i = pEnumICMProfilesA(dc, icm_enum, (LPARAM)&k);
    say("API %s profile enum: %d %s calls %d", what, i, err(), k);
}

static void small_gdi(HDC dc)
{
    G(BOOL, GetMiterLimit, HDC, PFLOAT);
    G(BOOL, SetMiterLimit, HDC, FLOAT, PFLOAT);
    G(int, DrawEscape, HDC, int, int, LPCSTR);
    G(BOOL, GetCharWidthW, HDC, UINT, UINT, LPINT);
    G(DWORD, GetKerningPairs, HDC, DWORD, LPKERNINGPAIR);
    G(BOOL, UpdateICMRegKeyA, DWORD, LPSTR, LPSTR, UINT);
    if (pGetMiterLimit && pSetMiterLimit) {
        union { FLOAT f; DWORD d; } v, o;
        v.d = 0;
        CLR;
        BOOL r = pGetMiterLimit(dc, &v.f);
        say("API miter default: %d %s %lx", r, err(), v.d);
        static const FLOAT t[] = { 2.5f, 1.0f, 0.5f, 0.0f, -3.0f, 100000.0f };
        for (int i = 0; i < 6; i++) {
            o.d = 1;
            CLR;
            r = pSetMiterLimit(dc, t[i], &o.f);
            const char *e = err();
            pGetMiterLimit(dc, &v.f);
            say("API miter set %d: %d %s old %lx now %lx", i, r, e, o.d, v.d);
        }
        SaveDC(dc);
        pSetMiterLimit(dc, 3.0f, 0);
        RestoreDC(dc, -1);
        pGetMiterLimit(dc, &v.f);
        say("API miter restored: %lx", v.d);
        CLR;
        r = pGetMiterLimit(dc, 0);
        say("API miter null: %d %s", r, err());
        /* a sharp corner, widened: is the point there? */
        for (int i = 0; i < 4; i++) {
            LOGBRUSH lb = { BS_SOLID, 0, 0 };
            HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, &lb, 0, 0);
            HGDIOBJ old = SelectObject(dc, pen);
            static const FLOAT lim[4] = { 10.0f, 1.0f, 3.0f, 5.0f };
            pSetMiterLimit(dc, lim[i], 0);
            BeginPath(dc);
            MoveToEx(dc, 10, 100, 0);
            LineTo(dc, 100, 80);
            LineTo(dc, 10, 60);
            EndPath(dc);
            RECT box;
            WidenPath(dc);
            HRGN g = PathToRegion(dc);
            GetRgnBox(g, &box);
            say("API miter corner %d: right %ld", i, box.right);
            DeleteObject(g);
            BeginPath(dc);
            MoveToEx(dc, 10, 100, 0);
            LineTo(dc, 10, 10);
            LineTo(dc, 100, 10);
            EndPath(dc);
            WidenPath(dc);
            g = PathToRegion(dc);
            GetRgnBox(g, &box);
            say("API miter square %d: %ld %ld corner %d", i, box.left, box.top, PtInRegion(g, 7, 7));
            DeleteObject(g);
            SelectObject(dc, old);
            DeleteObject(pen);
        }
        pSetMiterLimit(dc, 10.0f, 0);
    }
    if (pDrawEscape) {
        CLR;
        int r = pDrawEscape(dc, 8, 0, 0);
        say("API drawescape query: %d %s", r, err());
        int q = 0x1234;
        CLR;
        r = pDrawEscape(dc, 8, 4, (LPCSTR)&q);
        say("API drawescape query unknown: %d %s", r, err());
        CLR;
        r = pDrawEscape(dc, 0x1234, 0, 0);
        say("API drawescape unknown: %d %s", r, err());
    }
    HFONT f = CreateFontA(-20, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "Arial");
    HGDIOBJ of = SelectObject(dc, f);
    if (pGetCharWidthW) {
        static INT a[300], w[300];
        CLR;
        BOOL r = pGetCharWidthW(dc, 32, 126, w);
        const char *e = err();
        GetCharWidthA(dc, 32, 126, a);
        int d = 0;
        for (int i = 0; i < 95; i++)
            d += a[i] != w[i];
        say("API widthw ascii: %d %s differ %d", r, e, d);
        CLR;
        r = pGetCharWidthW(dc, 0x410, 0x412, w);
        say("API widthw past 255: %d %s", r, err());
        INT x[4];
        GetCharWidthA(dc, 'A', 'A', x);
        r = pGetCharWidthW(dc, 0x20AC, 0x20AC, w);
        WCHAR euro = 0x20AC;
        char byte = 0;
        WideCharToMultiByte(CP_ACP, 0, &euro, 1, &byte, 1, 0, 0);
        GetCharWidthA(dc, (BYTE)byte, (BYTE)byte, a);
        say("API widthw euro: %d as the ANSI character %d", r, w[0] == a[0]);
        CLR;
        r = pGetCharWidthW(dc, 66, 65, w);
        say("API widthw reversed: %d %s", r, err());
    }
    if (pGetKerningPairs) {
        DWORD a = GetKerningPairsA(dc, 0, 0), b = pGetKerningPairs(dc, 0, 0);
        say("API kerning: same %d", a == b);
    }
    SelectObject(dc, of);
    DeleteObject(f);
    if (pUpdateICMRegKeyA) {
        char b[MAX_PATH] = "sRGB";
        for (UINT c = 0; c < 9; c++) {
            CLR;
            BOOL r = pUpdateICMRegKeyA(0, "C:\\nosuch.icm", b, c);
            say("API icm regkey %d: %d %s", c, r, err());
        }
    }
}

static int CALLBACK face_there(const LOGFONTA *l, const TEXTMETRICA *t, DWORD type, LPARAM lp)
{
    (void)l; (void)t; (void)type;
    (*(int *)lp)++;
    return 1;
}
static int faces(HDC dc, const char *n)
{
    int k = 0;
    EnumFontFamiliesA(dc, n, (FONTENUMPROCA)face_there, (LPARAM)&k);
    return k;
}
static void fot(HDC dc)
{
    G(BOOL, CreateScalableFontResourceA, DWORD, LPCSTR, LPCSTR, LPCSTR);
    if (!pCreateScalableFontResourceA)
        return;
    static const struct { const char *dir, *file, *name; } fonts[] = {
        { "C:\\WINDOWS\\FONTS", "ARIAL.TTF", "Arial" }, { "C:\\TT", "LSANS.TTF", "Liberation Sans" },
        { "C:\\", "LSANS.TTF", "Liberation Sans" },
    };
    static BYTE d[4096];
    char ttf[MAX_PATH];
    int font = -1;
    do {
        if (++font == 3) {
            say("INFO fot: no font to try with");
            return;
        }
        wsprintfA(ttf, "%s\\%s", fonts[font].dir, fonts[font].file);
    } while (GetFileAttributesA(ttf) == ~0u);
    DeleteFileA("C:\\APIP1.FOT");
    /* it names the font without its folder: found in Windows' folder of
     * fonts, elsewhere next to the .FOT file */
    char second[MAX_PATH];
    wsprintfA(second, "%s\\APIP2.FOT", font ? fonts[font].dir : "C:");
    DeleteFileA(second);
    const struct { const char *n; DWORD hidden; LPCSTR fot, ttf, path; } c[] = {
        { "full", 0, "C:\\APIP1.FOT", ttf, 0 },
        { "exists", 0, "C:\\APIP1.FOT", ttf, 0 },
        { "path", 1, second, fonts[font].file, fonts[font].dir },
        { "no ttf", 0, "C:\\APIP3.FOT", "C:\\NOSUCH.TTF", 0 },
        { "not a font", 0, "C:\\APIP3.FOT", "C:\\AUTOEXEC.BAT", 0 },
        { "no names", 0, "C:\\APIP3.FOT", 0, 0 },
    };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        CLR;
        BOOL r = pCreateScalableFontResourceA(c[i].hidden, c[i].fot, c[i].ttf, c[i].path);
        say("API fot %s: %d %s", c[i].n, r, err());
    }
    for (int k = 1; k <= 2; k++) {
        HANDLE h = CreateFileA(k == 2 ? second : "C:\\APIP1.FOT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
        DWORD got = 0;
        ReadFile(h, d, sizeof d, &got, 0);
        CloseHandle(h);
        DWORD ne = got > 0x40 ? *(DWORD *)(d + 0x3C) : 0;
        say("API fot file %d: ne %lx sig %c%c", k, ne, d[ne], d[ne + 1]);
        /* its data, from the new header on */
        for (DWORD o = ne; o < got; o += 32) {
            char s[80], *p = s;
            for (DWORD j = o; j < o + 32 && j < got; j++)
                p += wsprintfA(p, "%02x", d[j]);
            say("INFO fot %d %03lx %s", k, o, s);
        }
    }
    CLR;
    int a = AddFontResourceA("C:\\APIP1.FOT");
    const char *e = err();
    say("API fot add: %d %s there %d", a, e, faces(dc, fonts[font].name) != 0);
    CLR;
    a = RemoveFontResourceA("C:\\APIP1.FOT");
    e = err();
    say("API fot remove: %d %s", a, e);
    say("INFO fot removed: there %d", faces(dc, fonts[font].name) != 0);
    a = AddFontResourceA(second);
    say("API fot add hidden: %d", a);
    RemoveFontResourceA(second);
    DeleteFileA("C:\\APIP1.FOT");
    DeleteFileA(second);
    DeleteFileA("C:\\APIP3.FOT");
}

static int has(const char *cmd, const char *opt)
{
    for (; *cmd; cmd++) {
        int i = 0;
        while (opt[i] && (cmd[i] & ~0x20) == (opt[i] & ~0x20))
            i++;
        if (!opt[i])
            return 1;
    }
    return 0;
}

/* /G:name runs one group */
static int group(const char *cmd, const char *name)
{
    char opt[24];
    wsprintfA(opt, " /G:%s", name);
    return !has(cmd, " /G:") || has(cmd, opt);
}

static LONG WINAPI crash(EXCEPTION_POINTERS *e)
{
    say("API crash %lx", e->ExceptionRecord->ExceptionCode);
    note("APIPROBE: FAIL");
    note("ALLDONE");
    ExitProcess(1);
}

void WINAPI start(void)
{
    char me[MAX_PATH];
    const char *cmd = GetCommandLineA();
    if (has(cmd, " /WAIT")) {
        Sleep(20000);
        ExitProcess(0);
    }
    GetModuleFileNameA(0, me, sizeof me);
    k32 = GetModuleHandleA("KERNEL32.DLL");
    gdi = GetModuleHandleA("GDI32.DLL");
    check = has(cmd, " /C");
    if (!has(cmd, " /T")) {
        log_file = CreateFileA("C:\\APIPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, 0, 0);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = 0;
    }
    HDC scr = CreateDCA("DISPLAY", 0, 0, 0), mem = CreateCompatibleDC(scr);
    HBITMAP bm = CreateCompatibleBitmap(scr, 160, 160);
    SelectObject(mem, bm);
    SetUnhandledExceptionFilter(crash);
    if (group(cmd, "stubs")) {
        stubs(k32, stubs_kernel32, sizeof stubs_kernel32 / sizeof stubs_kernel32[0]);
        stubs(gdi, stubs_gdi32, sizeof stubs_gdi32 / sizeof stubs_gdi32[0]);
    }
    if (group(cmd, "process"))
        process();
    if (group(cmd, "memory"))
        memory(me);
    if (group(cmd, "pipes"))
        pipes();
    if (group(cmd, "gdi"))
        small_gdi(mem);
    if (group(cmd, "colours")) {
        colours(scr, "screen");
        colours(mem, "memory");
    }
    if (group(cmd, "fot"))
        fot(mem);
    if (group(cmd, "files"))
        files();
    if (group(cmd, "settings"))
        settings();
    if (group(cmd, "fibers"))
        fibers();
    if (check) {
        say("APIPROBE: %d as Windows 98, %d known differences, %d others", same, known, bad);
        note(bad ? "APIPROBE: FAIL" : "APIPROBE: PASS");
    }
    note("ALLDONE");
    ExitProcess(bad != 0);
}
