/* DBGTEST.EXE - the Win32 debugging API (w32/kernel32/debug.c, docs/
 * cleanroom/debug-api.md). The program is its own debugger and debuggee:
 *   - a child started with DEBUG_ONLY_THIS_PROCESS: the start events in
 *     order (process, its DLLs, the breakpoint before the entry point),
 *     the names behind lpImageName read with ReadProcessMemory,
 *     OutputDebugString, a thread's start and end, IsDebuggerPresent,
 *     DebugBreak (the INT 3 in the child's memory, a variable written
 *     with WriteProcessMemory), an access violation whose context the
 *     debugger changes with SetThreadContext so that the child goes on,
 *     the exit code;
 *   - DebugActiveProcess on a running child: not on itself, the attach
 *     events, a breakpoint, then TerminateProcess still reported;
 *   - a debugger that ends takes its debuggee with it;
 *   - just-in-time debugging from WIN.INI [AeDebug] (Auto=1): a child's
 *     unhandled fault starts DBGTEST as its debugger, which gets the
 *     fault's last chance.
 * "DBGTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef unsigned int u32;

static int check_no;

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "DBGTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

static char self[MAX_PATH];

/* no C library: what the compiler calls for zeroing */
void *memset(void *d, int c, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        ((volatile char *)d)[i] = (char)c;
    return d;
}

/* ------------------------------------------------------------ the child */

/* what the debugger writes into the child (the same image at the same
 * address in both, so its address is known to both) */
volatile u32 poke = 0;

static DWORD WINAPI thread_fn(LPVOID p)
{
    (void)p;
    return 42;
}

/* reads address 0: A1 00 00 00 00, five bytes, which the debugger skips */
u32 fault_read(void);
void fault_at(void);
__asm__(".text\n"
        ".globl _fault_read, _fault_at\n"
        "_fault_read:\n\t"
        "xorl %eax, %eax\n"
        "_fault_at:\n\t"
        "movl 0, %eax\n\t"
        "ret\n");

/* the debugged child: its exit code says what it saw (0: all well) */
static UINT child(void)
{
    if (!IsDebuggerPresent())
        return 101;
    OutputDebugStringA("hello, debugger");
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, thread_fn, NULL, 0, &id);
    if (!t)
        return 102;
    WaitForSingleObject(t, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    if (code != 42)
        return 103;
    DebugBreak();                   /* the debugger writes poke meanwhile */
    if (poke != 0xBEEF)
        return 104;
    if (fault_read() != 0x5150)     /* the debugger sets EAX and skips the read */
        return 105;
    return 7;
}

/* waits to be attached to, or to be ended */
static void __attribute__((noreturn)) sleeper(void)
{
    for (;;)
        Sleep(50);
}

/* attaches to pid and ends at once: the debuggee goes with it */
static UINT attach_and_go(DWORD pid)
{
    return DebugActiveProcess(pid) ? 0 : 1;
}

/* an unhandled fault for the just-in-time debugger */
static UINT crash(void)
{
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    *(volatile u32 *)0 = 1;
    return 0;
}

/* WIN.INI's debugger: "DBGTEST jit <pid> <event>" */
static UINT jit(DWORD pid, HANDLE ev)
{
    note("jit: debugging %lx, event %lx", pid, (DWORD)ev);
    if (!DebugActiveProcess(pid)) {
        note("jit: DebugActiveProcess(%lx): %lu", pid, GetLastError());
        return 1;
    }
    SetEvent(ev);
    int last_chance = 0;
    for (;;) {
        DEBUG_EVENT de;
        if (!WaitForDebugEvent(&de, 20000)) {
            note("jit: no event: %lu", GetLastError());
            return 2;
        }
        DWORD cont = DBG_CONTINUE;
        if (de.dwDebugEventCode == EXCEPTION_DEBUG_EVENT &&
            de.u.Exception.ExceptionRecord.ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
            if (!de.u.Exception.dwFirstChance)
                last_chance = 1;
            cont = DBG_EXCEPTION_NOT_HANDLED;
        }
        if (de.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) {
            CloseHandle(de.u.CreateProcessInfo.hProcess);
            CloseHandle(de.u.CreateProcessInfo.hThread);
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
        if (de.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT)
            break;
    }
    if (!last_chance)
        note("jit: the fault's last chance did not come");
    if (last_chance) {
        HANDLE ok = OpenEventA(EVENT_ALL_ACCESS, FALSE, "DBGTEST_JIT_OK");
        if (ok) {
            SetEvent(ok);
            CloseHandle(ok);
        }
    }
    return last_chance ? 0 : 3;
}

/* ------------------------------------------------------- the debugger */

static void read_name(HANDLE p, LPVOID at, char *out, u32 n)
{
    LPVOID name = NULL;
    SIZE_T got = 0;
    out[0] = 0;
    if (!at || !ReadProcessMemory(p, at, &name, sizeof name, &got) || !name)
        return;
    for (u32 i = 0; i + 1 < n; i++) {
        if (!ReadProcessMemory(p, (char *)name + i, out + i, 1, &got))
            break;
        out[i + 1] = 0;
        if (!out[i])
            break;
    }
}

static int ends_with(const char *s, const char *tail)
{
    int a = lstrlenA(s), b = lstrlenA(tail);
    return a >= b && !lstrcmpiA(s + a - b, tail);
}

static HANDLE start(const char *args, DWORD flags, PROCESS_INFORMATION *pi)
{
    char line[MAX_PATH + 60];
    STARTUPINFOA si;
    wsprintfA(line, "\"%s\" %s", self, args);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    CHECK(CreateProcessA(NULL, line, NULL, NULL, FALSE, flags, NULL, NULL, &si, pi), "CreateProcess %s: %lu",
          args, GetLastError());
    return pi->hProcess;
}

static void test_debug_child(void)
{
    PROCESS_INFORMATION pi;
    DEBUG_EVENT de;
    char name[MAX_PATH];
    start("child", DEBUG_ONLY_THIS_PROCESS, &pi);
    CHECK(!ContinueDebugEvent(pi.dwProcessId, pi.dwThreadId, DBG_CONTINUE), "continue before any event");

    CHECK(WaitForDebugEvent(&de, 10000), "first event: %lu", GetLastError());
    CHECK(de.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT, "first event %lu", de.dwDebugEventCode);
    CHECK(de.dwProcessId == pi.dwProcessId && de.dwThreadId == pi.dwThreadId, "ids %lx %lx", de.dwProcessId,
          de.dwThreadId);
    HANDLE hp = de.u.CreateProcessInfo.hProcess, thread_handle = de.u.CreateProcessInfo.hThread;
    CHECK(hp != NULL && thread_handle != NULL, "handles");
    CHECK(de.u.CreateProcessInfo.lpBaseOfImage == (LPVOID)GetModuleHandleA(NULL), "image base %p",
          de.u.CreateProcessInfo.lpBaseOfImage);
    CHECK(de.u.CreateProcessInfo.lpStartAddress != NULL, "start address");
    read_name(hp, de.u.CreateProcessInfo.lpImageName, name, sizeof name);
    CHECK(ends_with(name, "DBGTEST.EXE"), "image name '%s'", name);
    CHECK(!WaitForDebugEvent(&de, 50), "a second event before the first is continued");
    CHECK(GetLastError() == ERROR_SEM_TIMEOUT, "timeout error %lu", GetLastError());
    CHECK(ContinueDebugEvent(pi.dwProcessId, pi.dwThreadId, DBG_CONTINUE), "continue");
    note("process event, image %s", name);

    int dlls = 0, k32 = 0, breaks = 0, strings = 0, threads = 0, thread_ends = 0, faults = 0;
    DWORD exit_code = 0xFFFFFFFF;
    for (;;) {
        CHECK(WaitForDebugEvent(&de, 10000), "event: %lu", GetLastError());
        DWORD cont = DBG_CONTINUE;
        switch (de.dwDebugEventCode) {
        case LOAD_DLL_DEBUG_EVENT:
            CHECK(!breaks, "DLL %p after the breakpoint", de.u.LoadDll.lpBaseOfDll);
            read_name(hp, de.u.LoadDll.lpImageName, name, sizeof name);
            dlls++;
            if (ends_with(name, "KERNEL32.DLL")) {
                k32++;
                CHECK(de.u.LoadDll.lpBaseOfDll == (LPVOID)GetModuleHandleA("KERNEL32.DLL"), "KERNEL32 at %p",
                      de.u.LoadDll.lpBaseOfDll);
            }
            break;
        case EXCEPTION_DEBUG_EVENT: {
            EXCEPTION_RECORD *r = &de.u.Exception.ExceptionRecord;
            CHECK(de.u.Exception.dwFirstChance, "last chance of %lx", r->ExceptionCode);
            if (r->ExceptionCode == EXCEPTION_BREAKPOINT) {
                breaks++;
                if (breaks == 2) {      /* DebugBreak */
                    BYTE b = 0;
                    SIZE_T got = 0;
                    CHECK(ReadProcessMemory(hp, r->ExceptionAddress, &b, 1, &got) && got == 1 && b == 0xCC,
                          "INT 3 at %p: %x", r->ExceptionAddress, b);
                    u32 v = 0xBEEF;
                    CHECK(WriteProcessMemory(hp, (LPVOID)&poke, &v, sizeof v, &got) && got == sizeof v,
                          "WriteProcessMemory: %lu", GetLastError());
                    CHECK(!ReadProcessMemory(hp, (LPVOID)0x10, &v, 4, &got) && got == 0,
                          "reading page 0 of the child");
                }
            } else if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
                faults++;
                CHECK(r->ExceptionAddress == (PVOID)fault_at, "fault at %p", r->ExceptionAddress);
                CHECK(r->NumberParameters >= 2 && r->ExceptionInformation[1] == 0, "fault address");
                CONTEXT c;
                c.ContextFlags = CONTEXT_FULL;
                CHECK(thread_handle && GetThreadContext(thread_handle, &c), "GetThreadContext: %lu",
                      GetLastError());
                CHECK(c.Eip == (DWORD)fault_at, "context EIP %lx", c.Eip);
                c.Eip += 5;
                c.Eax = 0x5150;
                CHECK(SetThreadContext(thread_handle, &c), "SetThreadContext: %lu", GetLastError());
            } else {
                cont = DBG_EXCEPTION_NOT_HANDLED;
            }
            break;
        }
        case OUTPUT_DEBUG_STRING_EVENT: {
            char s[64];
            SIZE_T got = 0;
            WORD n = de.u.DebugString.nDebugStringLength;
            CHECK(!de.u.DebugString.fUnicode && n == 16, "string length %u", n);
            CHECK(ReadProcessMemory(hp, de.u.DebugString.lpDebugStringData, s, n, &got) && got == n,
                  "reading the string: %lu", GetLastError());
            CHECK(!lstrcmpA(s, "hello, debugger"), "string '%s'", s);
            strings++;
            break;
        }
        case CREATE_THREAD_DEBUG_EVENT:
            CHECK(de.u.CreateThread.lpStartAddress == (LPTHREAD_START_ROUTINE)thread_fn, "thread start %p",
                  de.u.CreateThread.lpStartAddress);
            CloseHandle(de.u.CreateThread.hThread);
            threads++;
            break;
        case EXIT_THREAD_DEBUG_EVENT:
            CHECK(de.u.ExitThread.dwExitCode == 42, "thread exit %lu", de.u.ExitThread.dwExitCode);
            thread_ends++;
            break;
        case EXIT_PROCESS_DEBUG_EVENT:
            exit_code = de.u.ExitProcess.dwExitCode;
            break;
        }
        CHECK(ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont), "continue %lu", de.dwDebugEventCode);
        if (de.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT)
            break;
    }
    note("%d DLLs, %d breakpoints, %d strings, %d+%d thread events, %d faults, exit %lu", dlls, breaks, strings,
         threads, thread_ends, faults, exit_code);
    CHECK(k32 == 1 && dlls >= 2, "DLL events %d (KERNEL32 %d)", dlls, k32);
    CHECK(breaks == 2 && strings == 1 && threads == 1 && thread_ends == 1 && faults == 1, "events");
    CHECK(exit_code == 7, "the child's exit code %lu (its checks)", exit_code);
    CHECK(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0, "the child ended");
    CloseHandle(hp);
    CloseHandle(thread_handle);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
}

static void test_attach(void)
{
    PROCESS_INFORMATION pi;
    DEBUG_EVENT de;
    CHECK(!DebugActiveProcess(GetCurrentProcessId()), "DebugActiveProcess on itself");
    start("sleep", 0, &pi);
    Sleep(200);
    CHECK(DebugActiveProcess(pi.dwProcessId), "DebugActiveProcess: %lu", GetLastError());
    CHECK(!DebugActiveProcess(pi.dwProcessId), "a second DebugActiveProcess");
    CHECK(WaitForDebugEvent(&de, 5000) && de.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT, "attach: process event");
    CHECK(de.u.CreateProcessInfo.lpBaseOfImage == (LPVOID)GetModuleHandleA(NULL), "attach: image base");
    char name[MAX_PATH];
    read_name(de.u.CreateProcessInfo.hProcess, de.u.CreateProcessInfo.lpImageName, name, sizeof name);
    CHECK(ends_with(name, "DBGTEST.EXE"), "attach: image name '%s'", name);
    CloseHandle(de.u.CreateProcessInfo.hProcess);
    CloseHandle(de.u.CreateProcessInfo.hThread);
    int dlls = 0;
    for (;;) {
        CHECK(ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE), "attach: continue");
        CHECK(WaitForDebugEvent(&de, 5000), "attach: event");
        if (de.dwDebugEventCode != LOAD_DLL_DEBUG_EVENT)
            break;
        dlls++;
    }
    CHECK(dlls >= 2, "attach: %d DLLs", dlls);
    CHECK(de.dwDebugEventCode == EXCEPTION_DEBUG_EVENT &&
          de.u.Exception.ExceptionRecord.ExceptionCode == EXCEPTION_BREAKPOINT, "attach: breakpoint (%lu)",
          de.dwDebugEventCode);
    CHECK(ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE), "attach: continue the breakpoint");
    Sleep(100);                     /* it runs again */
    CHECK(TerminateProcess(pi.hProcess, 9), "TerminateProcess");
    CHECK(WaitForDebugEvent(&de, 5000) && de.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT &&
          de.u.ExitProcess.dwExitCode == 9, "attach: exit event");
    CHECK(ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE), "attach: continue the exit");
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    note("DebugActiveProcess: %d DLLs, breakpoint, exit", dlls);
}

/* a debugger that ends ends its debuggee (Windows 98 cannot detach) */
static void test_debugger_ends(void)
{
    PROCESS_INFORMATION s, m;
    char args[40];
    start("sleep", 0, &s);
    Sleep(200);
    wsprintfA(args, "attach %lu", s.dwProcessId);
    start(args, 0, &m);
    CHECK(WaitForSingleObject(m.hProcess, 10000) == WAIT_OBJECT_0, "the attaching debugger ended");
    DWORD code = 0;
    GetExitCodeProcess(m.hProcess, &code);
    CHECK(code == 0, "the attaching debugger failed (%lu)", code);
    CHECK(WaitForSingleObject(s.hProcess, 5000) == WAIT_OBJECT_0, "the debuggee went with its debugger");
    CloseHandle(s.hProcess); CloseHandle(s.hThread);
    CloseHandle(m.hProcess); CloseHandle(m.hThread);
    note("a debugger that ends takes its debuggee");
}

static void test_jit(void)
{
    char line[MAX_PATH + 20];
    PROCESS_INFORMATION pi;
    HANDLE ok = CreateEventA(NULL, TRUE, FALSE, "DBGTEST_JIT_OK");
    wsprintfA(line, "\"%s\" jit %%ld %%ld", self);
    char wd[MAX_PATH];
    GetWindowsDirectoryA(wd, sizeof wd);
    CreateDirectoryA(wd, NULL);         /* WIN.INI's folder: the test disk may have none */
    CHECK(WriteProfileStringA("AeDebug", "Debugger", line), "WIN.INI in %s, Debugger: %lu", wd, GetLastError());
    CHECK(WriteProfileStringA("AeDebug", "Auto", "1"), "WIN.INI Auto: %lu", GetLastError());
    start("crash", 0, &pi);
    DWORD w = WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    DWORD got = WaitForSingleObject(ok, 5000);
    WriteProfileStringA("AeDebug", NULL, NULL);
    CHECK(w == WAIT_OBJECT_0, "the faulting child ended");
    CHECK(code == EXCEPTION_ACCESS_VIOLATION, "its exit code %lx", code);
    CHECK(got == WAIT_OBJECT_0, "the just-in-time debugger had the fault's last chance");
    CloseHandle(ok);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    note("just-in-time debugger from WIN.INI");
}

static DWORD num(const char **p)
{
    DWORD v = 0;
    while (**p == ' ')
        (*p)++;
    while (**p >= '0' && **p <= '9')
        v = v * 10 + (DWORD)(*(*p)++ - '0');
    return v;
}

void WINAPI start_(void) __asm__("_start@0");
void WINAPI start_(void)
{
    GetModuleFileNameA(NULL, self, sizeof self);
    const char *c = GetCommandLineA();
    if (*c == '"') {
        for (c++; *c && *c != '"'; c++) ;
        if (*c) c++;
    } else {
        while (*c && *c != ' ') c++;
    }
    while (*c == ' ')
        c++;
    if (!lstrcmpA(c, "child"))
        ExitProcess(child());
    if (!lstrcmpA(c, "sleep"))
        sleeper();
    if (!lstrcmpA(c, "crash"))
        ExitProcess(crash());
    if (c[0] == 'a' && c[1] == 't' && c[2] == 't' && c[5] == 'h') {
        c += 6;
        ExitProcess(attach_and_go(num(&c)));
    }
    if (c[0] == 'j' && c[1] == 'i' && c[2] == 't') {
        c += 3;
        DWORD pid = num(&c);
        ExitProcess(jit(pid, (HANDLE)num(&c)));
    }
    test_debug_child();
    test_attach();
    test_debugger_ends();
    test_jit();
    note("PASS (%d checks)", check_no);
    ExitProcess(0);
}
