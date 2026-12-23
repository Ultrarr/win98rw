/* KERNEL32.DLL for win98rw: the Win32 debugging API.
 *
 * A thread debugs a process it started with DEBUG_PROCESS or
 * DEBUG_ONLY_THIS_PROCESS, or one it attached to with DebugActiveProcess.
 * The process tells its debugger what happens to it in debug events
 * (process and thread start and end, DLLs coming and going, exceptions,
 * OutputDebugString): the thread the event is about stops, with the other
 * threads of its process, until the debugger has taken the event with
 * WaitForDebugEvent and let it go with ContinueDebugEvent. The debugger
 * reads and writes the process's memory with ReadProcessMemory and
 * WriteProcessMemory (api.c, vendor API 324h) and its registers with
 * GetThreadContext and SetThreadContext (thread.c), which see the context
 * of the exception while the thread is stopped in one. A debugger that
 * ends takes its processes with it, as on Windows 98. Specification:
 * docs/cleanroom/debug-api.md.
 *
 * The events are kept in KERNEL32's image, which every process shares,
 * like the other objects; the system DLLs are never interrupted, so no
 * locks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"

#ifndef STATUS_DEBUGGER_INACTIVE
#define STATUS_DEBUGGER_INACTIVE 0xC0000354
#endif

enum { EV_FREE, EV_QUEUED, EV_GIVEN, EV_DONE };
struct dbgev {
    u8 state;
    u8 thaw;                /* its continue lets the process's threads go (DebugActiveProcess) */
    u32 seq;                /* the order of the events */
    u32 to;                 /* the debugger's thread */
    u32 from;               /* the thread that waits for the continue, 0: none */
    struct proc *proc;
    DWORD cont;             /* ContinueDebugEvent's status */
    DEBUG_EVENT ev;
};
#define MAX_EV 256
static struct dbgev evs[MAX_EV];
static u32 ev_seq;

/* DebugBreak: the breakpoint instruction, also the address the
 * breakpoints KERNEL32 reports by itself name (our choice) */
void k32_break_at(void);
__asm__(".text\n"
        ".globl _DebugBreak@0, _k32_break_at\n"
        "_DebugBreak@0:\n"
        "_k32_break_at:\n\t"
        "int3\n\t"
        "ret\n"
        ".section .drectve\n\t"
        ".ascii \" -export:\\\"DebugBreak@0\\\"\"\n"
        ".text");

static struct proc *proc_by_pid(DWORD pid)
{
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == pid)
            return &procs[i];
    return NULL;
}

/* 0: this process */
EXPORT DWORD WINAPI GetProcessVersion(DWORD pid)
{
    struct proc *p = pid ? proc_by_pid(pid) : cur;
    if (!p) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return p->version;
}

/* the process the debugger thread tid belongs to */
static struct proc *debugger_proc(u32 tid)
{
    struct thread *t = tid ? thread_by_tid(tid) : NULL;
    return t ? t->proc : NULL;
}

/* a handle for the debugger's process to an object of the debugged one */
static HANDLE handle_for(struct proc *owner, u8 type, u16 ref)
{
    if (!owner || !ref)
        return NULL;
    HANDLE h = h_new(type, ref);
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    handles[(u32)h / 4].owner = (u8)(owner - procs);
    if (type == H_PROC)
        procs[ref - 1].refs++;
    else
        obj_addref(type, ref);
    return h;
}

/* stops (on) or lets go the threads of p, all but except */
static void freeze_proc(struct proc *p, struct thread *except, int on)
{
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->proc != p || t->state != T_RUN || t == except || t->dbg_frozen == (u8)on)
            continue;
        thread_freeze(t, on);
    }
}

/* the handles an event that nobody will take carries */
static void ev_drop(struct dbgev *e)
{
    if (e->state == EV_QUEUED) {
        if (e->ev.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) {
            if (e->ev.u.CreateProcessInfo.hProcess)
                CloseHandle(e->ev.u.CreateProcessInfo.hProcess);
            if (e->ev.u.CreateProcessInfo.hThread)
                CloseHandle(e->ev.u.CreateProcessInfo.hThread);
        } else if (e->ev.dwDebugEventCode == CREATE_THREAD_DEBUG_EVENT && e->ev.u.CreateThread.hThread) {
            CloseHandle(e->ev.u.CreateThread.hThread);
        }
    }
    e->state = EV_FREE;
    e->from = 0;
}

/* the events of p, or to debugger thread tid (0: any), go */
static void purge(struct proc *p, u32 tid)
{
    for (u32 i = 0; i < MAX_EV; i++) {
        struct dbgev *e = &evs[i];
        if (e->state != EV_FREE && ((p && e->proc == p) || (tid && e->to == tid))) {
            u32 from = e->from;
            ev_drop(e);
            if (from)
                k32_wake(from);     /* it finds its event gone */
        }
    }
}

/* queues an event of p for its debugger; NULL if there is no room */
static struct dbgev *post(struct proc *p, const DEBUG_EVENT *ev, u32 from, int thaw)
{
    for (u32 i = 0; i < MAX_EV; i++) {
        struct dbgev *e = &evs[i];
        if (e->state != EV_FREE)
            continue;
        e->state = EV_QUEUED;
        e->thaw = (u8)thaw;
        e->seq = ++ev_seq;
        e->to = p->dbg_tid;
        e->from = from;
        e->proc = p;
        e->cont = 0;
        e->ev = *ev;
        k32_wake(p->dbg_tid);
        return e;
    }
    return NULL;
}

/* The running thread tells its process's debugger about ev and waits,
 * with the process's other threads stopped, until the debugger lets it
 * go: its ContinueDebugEvent status, or dflt when there was none (the
 * debugger has gone). */
static DWORD report(DEBUG_EVENT *ev, DWORD dflt)
{
    struct proc *p = cur;
    struct thread *me = k32_self();
    if (!p->dbg_tid)
        return dflt;
    ev->dwProcessId = p->pid;
    ev->dwThreadId = me->tid;
    freeze_proc(p, me, 1);
    struct dbgev *e = post(p, ev, me->tid, 0);
    while (!e && p->dbg_tid) {          /* every slot taken: the debugger works through them */
        k32_sleep(10);
        e = post(p, ev, me->tid, 0);
    }
    DWORD c = dflt;
    while (e && e->from == me->tid && e->state != EV_DONE && p->dbg_tid)
        k32_wait(INFINITE, 0);
    if (e && e->from == me->tid && e->state == EV_DONE) {
        c = e->cont;
        e->state = EV_FREE;
        e->from = 0;
    }
    freeze_proc(p, me, 0);
    return c;
}

static void image_info(DEBUG_EVENT *ev, struct module *m)
{
    ev->u.LoadDll.hFile = NULL;
    ev->u.LoadDll.lpBaseOfDll = (LPVOID)m->base;
    ev->u.LoadDll.dwDebugInfoFileOffset = 0;
    ev->u.LoadDll.nDebugInfoSize = 0;
    m->path_at = m->path;
    ev->u.LoadDll.lpImageName = &m->path_at;
    ev->u.LoadDll.fUnicode = 0;
}

void dbg_spawned(struct proc *child, struct proc *parent)
{
    if (parent->dbg_tid && parent->dbg_kids) {
        child->dbg_tid = parent->dbg_tid;
        child->dbg_kids = 1;
        child->dbg_new = 1;
    }
}

/* The program is mapped: CREATE_PROCESS_DEBUG_EVENT, then KERNEL32,
 * which every process has from the start */
void dbg_process_start(struct module *exe)
{
    struct proc *p = cur;
    if (!p->dbg_tid || p->dbg_started)
        return;
    p->dbg_started = 1;
    struct thread *me = k32_self();
    struct proc *d = debugger_proc(p->dbg_tid);
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = CREATE_PROCESS_DEBUG_EVENT;
    CREATE_PROCESS_DEBUG_INFO *ci = &ev.u.CreateProcessInfo;
    ci->hProcess = handle_for(d, H_PROC, (u16)(p - procs + 1));
    ci->hThread = handle_for(d, H_THREAD, (u16)(me - threads + 1));
    ci->lpBaseOfImage = (LPVOID)exe->base;
    ci->lpThreadLocalBase = &me->teb;
    ci->lpStartAddress = (LPTHREAD_START_ROUTINE)exe->entry;
    exe->path_at = exe->path;
    ci->lpImageName = &exe->path_at;
    report(&ev, DBG_CONTINUE);
    dbg_dll_load(k32_mod);
}

void dbg_dll_load(struct module *m)
{
    if (!cur->dbg_tid || !cur->dbg_started || !m->is_dll)
        return;
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = LOAD_DLL_DEBUG_EVENT;
    image_info(&ev, m);
    report(&ev, DBG_CONTINUE);
}

void dbg_dll_unload(struct module *m)
{
    if (!cur->dbg_tid || !cur->dbg_started || !m->is_dll)
        return;
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = UNLOAD_DLL_DEBUG_EVENT;
    ev.u.UnloadDll.lpBaseOfDll = (LPVOID)m->base;
    report(&ev, DBG_CONTINUE);
}

static void here_context(CONTEXT *ctx)
{
    u16 s;
    memset(ctx, 0, sizeof *ctx);
    ctx->ContextFlags = CONTEXT_FULL;
    __asm__ volatile("mov %%cs, %0" : "=r"(s)); ctx->SegCs = s;
    __asm__ volatile("mov %%ss, %0" : "=r"(s)); ctx->SegSs = s;
    __asm__ volatile("mov %%ds, %0" : "=r"(s)); ctx->SegDs = s;
    __asm__ volatile("mov %%es, %0" : "=r"(s)); ctx->SegEs = s;
    __asm__ volatile("mov %%fs, %0" : "=r"(s)); ctx->SegFs = s;
    __asm__ volatile("mov %%gs, %0" : "=r"(s)); ctx->SegGs = s;
    __asm__ volatile("pushfl; popl %0" : "=r"(ctx->EFlags));
    ctx->Esp = (u32)__builtin_frame_address(0);
    ctx->Ebp = *(u32 *)__builtin_frame_address(0);
    ctx->Eip = (u32)k32_break_at + 1;
}

/* A process started for its debugger stops at a breakpoint once its DLLs
 * are loaded, before the program's entry point. Our choice: the event
 * is made here rather than by an INT 3, so the debugger may pass it on
 * (DBG_EXCEPTION_NOT_HANDLED) without ending the process. */
void dbg_initial_break(void)
{
    if (!cur->dbg_tid || !cur->dbg_new)
        return;
    cur->dbg_new = 0;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    memset(&rec, 0, sizeof rec);
    rec.ExceptionCode = EXCEPTION_BREAKPOINT;
    rec.ExceptionAddress = (PVOID)k32_break_at;
    here_context(&ctx);
    dbg_exception(&rec, &ctx, 1);
}

void dbg_thread_start(struct thread *t, u32 start)
{
    if (!cur->dbg_tid || !cur->dbg_started)
        return;
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = CREATE_THREAD_DEBUG_EVENT;
    ev.u.CreateThread.hThread = handle_for(debugger_proc(cur->dbg_tid), H_THREAD, (u16)(t - threads + 1));
    ev.u.CreateThread.lpThreadLocalBase = &t->teb;
    ev.u.CreateThread.lpStartAddress = (LPTHREAD_START_ROUTINE)start;
    report(&ev, DBG_CONTINUE);
}

void dbg_thread_exit(u32 code)
{
    if (!cur->dbg_tid || !cur->dbg_started)
        return;
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = EXIT_THREAD_DEBUG_EVENT;
    ev.u.ExitThread.dwExitCode = code;
    report(&ev, DBG_CONTINUE);
}

/* TerminateThread: the thread cannot tell, so the event is queued for it */
void dbg_thread_killed(struct thread *t, u32 code)
{
    struct proc *p = t->proc;
    if (!p->dbg_tid || !p->dbg_started)
        return;
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = EXIT_THREAD_DEBUG_EVENT;
    ev.dwProcessId = p->pid;
    ev.dwThreadId = t->tid;
    ev.u.ExitThread.dwExitCode = code;
    post(p, &ev, 0, 0);
}

void dbg_process_exit(u32 code)
{
    struct proc *p = cur;
    if (!p->dbg_tid)
        return;
    if (p->dbg_started) {
        DEBUG_EVENT ev;
        memset(&ev, 0, sizeof ev);
        ev.dwDebugEventCode = EXIT_PROCESS_DEBUG_EVENT;
        ev.u.ExitProcess.dwExitCode = code;
        report(&ev, DBG_CONTINUE);
    }
    p->dbg_tid = 0;
}

/* TerminateProcess from another process: the debugger still hears of it */
void dbg_process_killed(struct proc *p, u32 code)
{
    if (!p->dbg_tid)
        return;
    purge(p, 0);
    if (p->dbg_started) {
        struct thread *t = NULL;
        for (u32 i = 0; i < threads_top && !t; i++)
            if (threads[i].proc == p && threads[i].state != T_FREE)
                t = &threads[i];
        DEBUG_EVENT ev;
        memset(&ev, 0, sizeof ev);
        ev.dwDebugEventCode = EXIT_PROCESS_DEBUG_EVENT;
        ev.dwProcessId = p->pid;
        ev.dwThreadId = t ? t->tid : p->pid + 1;
        ev.u.ExitProcess.dwExitCode = code;
        post(p, &ev, 0, 0);
    }
    p->dbg_tid = 0;
}

/* A thread ends: the processes it debugged end too (Windows 98 has no
 * way to detach), and its events go */
void dbg_thread_gone(struct thread *t)
{
    u32 tid = t->tid;
    purge(NULL, tid);
    for (u32 i = 1; i < proc_tab.cap; i++) {
        struct proc *p = &procs[i];
        if (p->state != P_RUN || p->dbg_tid != tid)
            continue;
        p->dbg_tid = 0;
        purge(p, 0);
        if (p != cur)
            proc_kill(p, STATUS_DEBUGGER_INACTIVE);
    }
}

DWORD dbg_exception(EXCEPTION_RECORD *rec, CONTEXT *ctx, int first)
{
    struct proc *p = cur;
    if (!p->dbg_tid || !p->dbg_started)
        return 0;
    struct thread *me = k32_self();
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = EXCEPTION_DEBUG_EVENT;
    ev.u.Exception.ExceptionRecord = *rec;
    ev.u.Exception.ExceptionRecord.ExceptionRecord = NULL;
    ev.u.Exception.dwFirstChance = first ? 1 : 0;
    /* the debugger's GetThreadContext / SetThreadContext see this
     * context while the thread waits (in the shared heap: the debugger
     * runs in another address space) */
    CONTEXT *c = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *c);
    if (c) {
        *c = *ctx;
        me->dbg_ctx = c;
    }
    DWORD r = report(&ev, DBG_EXCEPTION_NOT_HANDLED);
    if (c) {
        me->dbg_ctx = NULL;
        *ctx = *c;
        HeapFree(W98RW_SharedHeap(), 0, c);
    }
    return r == DBG_CONTINUE ? DBG_CONTINUE : DBG_EXCEPTION_NOT_HANDLED;
}

/* --------------------------------------------------------------- the API */

EXPORT BOOL WINAPI IsDebuggerPresent(void) { return cur->dbg_tid != 0; }

EXPORT VOID WINAPI OutputDebugStringA(LPCSTR s)
{
    int n = s ? k32_probe_strlen(s, 0) : -1;
    if (n < 0)
        return;
    if (!cur->dbg_tid || !cur->dbg_started) {
        dbg("%s", s);
        return;
    }
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwDebugEventCode = OUTPUT_DEBUG_STRING_EVENT;
    ev.u.DebugString.lpDebugStringData = (LPSTR)s;
    ev.u.DebugString.fUnicode = 0;
    ev.u.DebugString.nDebugStringLength = (WORD)(n + 1 > 0xFFFF ? 0xFFFF : n + 1);
    report(&ev, DBG_CONTINUE);
}

EXPORT BOOL WINAPI WaitForDebugEvent(LPDEBUG_EVENT out, DWORD ms)
{
    struct thread *me = k32_self();
    if (!out) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    u32 start = k32_ms();
    for (;;) {
        struct dbgev *best = NULL;
        for (u32 i = 0; i < MAX_EV; i++) {
            struct dbgev *e = &evs[i];
            if (e->state != EV_QUEUED || e->to != me->tid || (best && best->seq < e->seq))
                continue;
            /* one event of a process at a time: the next once this one is continued */
            int busy = 0;
            for (u32 k = 0; k < MAX_EV && !busy; k++)
                busy = evs[k].state == EV_GIVEN && evs[k].proc == e->proc && evs[k].to == me->tid;
            if (!busy)
                best = e;
        }
        if (best) {
            best->state = EV_GIVEN;
            *out = best->ev;
            return TRUE;
        }
        u32 gone = k32_ms() - start;
        if (ms != INFINITE && gone >= ms) {
            SETERR(ERROR_SEM_TIMEOUT);
            return FALSE;
        }
        k32_wait(ms == INFINITE ? INFINITE : ms - gone, 0);
    }
}

EXPORT BOOL WINAPI ContinueDebugEvent(DWORD pid, DWORD tid, DWORD status)
{
    struct thread *me = k32_self();
    if (status != DBG_CONTINUE && status != DBG_EXCEPTION_NOT_HANDLED) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    for (u32 i = 0; i < MAX_EV; i++) {
        struct dbgev *e = &evs[i];
        if (e->state != EV_GIVEN || e->to != me->tid || e->ev.dwProcessId != pid || e->ev.dwThreadId != tid)
            continue;
        e->cont = status;
        /* its last event: the debugger is done with it (its end must not
         * take the process along, which has yet to finish ending) */
        if (e->ev.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT && e->proc->dbg_tid == me->tid)
            e->proc->dbg_tid = 0;
        if (e->thaw && e->proc->state == P_RUN)
            freeze_proc(e->proc, NULL, 0);
        if (e->from) {
            e->state = EV_DONE;
            k32_wake(e->from);
        } else {
            e->state = EV_FREE;
        }
        return TRUE;
    }
    SETERR(ERROR_INVALID_PARAMETER);
    return FALSE;
}

/* a copy of the struct module at m in p's memory (a process's own modules
 * are in its heap, in its address space) */
int remote_module(struct proc *p, const struct module *m, struct module *out)
{
    u32 as = p->as, n = sizeof *out, w = 0, src = (u32)m, dst = (u32)out;
    if (k32_vcall(W98RW_COPY_PROCESS_MEMORY, &as, &n, &w, &src, &dst) || n != sizeof *out)
        return 0;
    return 1;
}

/* the debugger attaches: the process's threads stop, and it hears of the
 * process, its threads and DLLs as if they had just come, then of a
 * breakpoint, whose continue lets the threads go (our choice: Windows 98
 * has no CreateRemoteThread to break in with) */
EXPORT BOOL WINAPI DebugActiveProcess(DWORD pid)
{
    struct thread *me = k32_self();
    struct proc *p = proc_by_pid(pid);
    if (!p || !p->as_live) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* not itself, not the first process, not one that is debugged, not
     * its own debugger (both would stop) */
    struct proc *mine = debugger_proc(cur->dbg_tid);
    if (p == cur || p == procs || p->dbg_tid || p == mine) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    p->dbg_tid = me->tid;
    p->dbg_kids = 0;
    p->dbg_new = 0;
    p->dbg_started = 1;
    freeze_proc(p, NULL, 1);
    struct thread *first = NULL;
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->proc == p && t->state == T_RUN && (!first || t->tid == p->pid + 1))
            first = t;
    }
    DEBUG_EVENT ev;
    memset(&ev, 0, sizeof ev);
    ev.dwProcessId = p->pid;
    ev.dwThreadId = first ? first->tid : p->pid + 1;
    ev.dwDebugEventCode = CREATE_PROCESS_DEBUG_EVENT;
    CREATE_PROCESS_DEBUG_INFO *ci = &ev.u.CreateProcessInfo;
    ci->hProcess = handle_for(cur, H_PROC, (u16)(p - procs + 1));
    ci->hThread = first ? handle_for(cur, H_THREAD, (u16)(first - threads + 1)) : NULL;
    ci->lpThreadLocalBase = first ? &first->teb : NULL;
    struct module exe;
    if (p->exe && remote_module(p, p->exe, &exe)) {
        ci->lpBaseOfImage = (LPVOID)exe.base;
        ci->lpStartAddress = (LPTHREAD_START_ROUTINE)exe.entry;
        ci->lpImageName = exe.path_at ? &p->exe->path_at : NULL;
    }
    post(p, &ev, 0, 0);
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->proc != p || t->state != T_RUN || t == first)
            continue;
        memset(&ev.u, 0, sizeof ev.u);
        ev.dwThreadId = t->tid;
        ev.dwDebugEventCode = CREATE_THREAD_DEBUG_EVENT;
        ev.u.CreateThread.hThread = handle_for(cur, H_THREAD, (u16)(t - threads + 1));
        ev.u.CreateThread.lpThreadLocalBase = &t->teb;
        post(p, &ev, 0, 0);
    }
    ev.dwThreadId = first ? first->tid : p->pid + 1;
    /* its DLLs: KERNEL32, the shared ones it uses, then its own */
    memset(&ev.u, 0, sizeof ev.u);
    ev.dwDebugEventCode = LOAD_DLL_DEBUG_EVENT;
    image_info(&ev, k32_mod);
    post(p, &ev, 0, 0);
    for (u32 i = 0; i < p->nuses; i++) {
        memset(&ev.u, 0, sizeof ev.u);
        image_info(&ev, p->uses[i]);
        post(p, &ev, 0, 0);
    }
    struct module m;
    u32 n = 0;
    for (struct module *at = p->mods; at && n < 512 && remote_module(p, at, &m); at = m.next, n++) {
        if (!m.is_dll)
            continue;
        memset(&ev.u, 0, sizeof ev.u);
        ev.u.LoadDll.lpBaseOfDll = (LPVOID)m.base;
        ev.u.LoadDll.lpImageName = m.path_at ? &at->path_at : NULL;
        post(p, &ev, 0, 0);
    }
    memset(&ev.u, 0, sizeof ev.u);
    ev.dwDebugEventCode = EXCEPTION_DEBUG_EVENT;
    ev.u.Exception.ExceptionRecord.ExceptionCode = EXCEPTION_BREAKPOINT;
    ev.u.Exception.ExceptionRecord.ExceptionAddress = (PVOID)k32_break_at;
    ev.u.Exception.dwFirstChance = 1;
    if (!post(p, &ev, 0, 1))
        freeze_proc(p, NULL, 0);        /* no room: it goes on now */
    return TRUE;
}

/* Just-in-time debugging, as Windows 98 does it: an exception nobody
 * handles starts the debugger WIN.INI names, when [AeDebug] has Auto=1:
 *   [AeDebug]
 *   Debugger=C:\TOOLS\DBG.EXE -p %ld -e %ld
 *   Auto=1
 * with the process id and an event that the debugger sets once it has
 * attached. 1 when it has: the exception goes to it. (With Auto=0 Windows
 * 98 offers a Debug button in its error box; ours has none yet.) */
static int fmt_(char *buf, u32 size, const char *f, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    int n = vsnprintf_(buf, size, f, ap);
    __builtin_va_end(ap);
    return n;
}

LONG dbg_jit(EXCEPTION_POINTERS *ep)
{
    (void)ep;
    char line[MAX_PATH], cmd[MAX_PATH + 40];
    if (cur == procs || cur->dbg_tid || !GetProfileIntA("AeDebug", "Auto", 0) ||
        !GetProfileStringA("AeDebug", "Debugger", "", line, sizeof line) || !line[0])
        return 0;
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!ev)
        return 0;
    fmt_(cmd, sizeof cmd, line, (long)cur->pid, (long)(u32)ev);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    dbg("k32: just-in-time debugger: %s\n", cmd);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(ev);
        return 0;
    }
    HANDLE w[2] = { ev, pi.hProcess };
    WaitForMultipleObjects(2, w, FALSE, INFINITE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(ev);
    return cur->dbg_tid != 0;
}
