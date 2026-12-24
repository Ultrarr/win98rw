/* KERNEL32.DLL for win98rw: threads and synchronisation.
 *
 * Every Win32 thread is a thread of the DPMI host (kernel/dpmi.c, vendor
 * API 310h-316h) with its own registers, FPU state and TEB (FS). The host
 * switches between the threads of the running process on the timer while
 * they run program code; KERNEL32 and the other system DLLs in the shared
 * arena are never interrupted, so the tables here need no locks. A thread
 * that waits goes round all threads with k32_yield (proc.c).
 *
 * Events, mutexes and semaphores are objects in KERNEL32's (shared) image,
 * so a named one is found from every process. Waits poll their objects
 * between turns of the other threads.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"

struct dyntab thread_tab = DYNTAB_INIT(struct thread, MAX_THREADS);
/* One more than the highest slot ever used: the table is memory on demand,
 * and a scan of all of it would take all its pages for good. */
u32 threads_top;
static u32 tgen;
static u8 zero_peb[0x200];              /* NT programs may look at fs:[30h] */

#define PSEUDO_THREAD ((HANDLE)0x7FFFFFFE)

static void sel_free(u16 sel)
{
    __asm__ volatile("int $0x31" :: "a"(1), "b"((u32)sel) : "memory", "cc");
}

struct thread *thread_new(struct proc *p)
{
    struct thread *t = NULL;
    for (u32 i = 0; i < threads_top && !t; i++)
        if (threads[i].state == T_FREE)
            t = &threads[i];
    if (!t && tab_grow(&thread_tab, threads_top + 1))
        t = &threads[threads_top];          /* never used: zeroed */
    if (!t)
        return NULL;
    if ((u32)(t - threads) >= threads_top)
        threads_top = (u32)(t - threads) + 1;
    int first = 1;
    for (u32 i = 0; i < threads_top; i++)
        if (&threads[i] != t && threads[i].state != T_FREE && threads[i].proc == p)
            first = 0;
    memset(t, 0, sizeof *t);
    t->proc = p;
    /* the first thread's id is its process id + 1 (USER32 relies on it) */
    t->tid = first ? p->pid + 1 : 0x80000000u | (++tgen & 0x7FFFF) << 12 | (u32)(t - threads);
    t->exit_code = STILL_ACTIVE;
    t->alive_ms = k32_ms();         /* not "not responding" before it could look */
    t->teb.seh = (void *)-1;
    t->teb.self = &t->teb;
    t->teb.tls_array = t->tls;
    t->teb.peb = zero_peb;
    t->teb.thread = t;
    t->teb.tid = t->tid;
    t->fs = dpmi_sel((u32)&t->teb, sizeof t->teb - 1, 0x40F2);
    if (!t->fs)
        return NULL;
    t->state = T_RUN;
    return t;
}

_Static_assert(__builtin_offsetof(struct teb, thread) == TEB_THREAD &&
               __builtin_offsetof(struct teb, flat_esp) == W98RW_TEB_FLAT_ESP &&
               __builtin_offsetof(struct teb, tid) == W98RW_TEB_TID, "TEB layout");

/* threads that have ended: their selector, and their stack while their
 * process's address space is the running one */
void thread_reap(void)
{
    struct thread *me = k32_self();
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->state != T_DONE || t == me)
            continue;
        if (t->io_file)             /* terminated between two chunks */
            file_reap_io(t);
        if (t->fs) {
            sel_free(t->fs);
            t->fs = 0;
        }
        if (t->proc == me->proc || t->proc->state != P_RUN) {
            u32 *h[2] = { &t->stack_h, &t->fiber_h };
            for (int k = 0; k < 2; k++) {
                if (*h[k] && t->proc == me->proc)
                    dpmi_free(*h[k]);
                *h[k] = 0;
            }
        }
        if (!t->refs && !t->stack_h && !t->fiber_h)
            t->state = T_FREE;
    }
}

static void user_thread_end(DWORD tid);

static void kill_kernel_thread(struct thread *t)
{
    u32 k = t->kid;
    k32_vcall(W98RW_THREAD_TERMINATE, &k, NULL, NULL, NULL, NULL);
}

static void stop_others(struct proc *p, u32 code, int tell)
{
    struct thread *me = k32_self();
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->state == T_RUN && t->proc == p && t != me) {
            kill_kernel_thread(t);
            t->exit_code = code;
            t->state = T_DONE;
            k32_reap_due = 1;
            if (!tell)
                continue;
            user_thread_end(t->tid);    /* its windows, before the process's */
            dbg_thread_gone(t);         /* the processes it debugged */
        }
    }
}

void thread_kill_others(struct proc *p, u32 code) { stop_others(p, code, 1); }
void thread_stop_others(struct proc *p, u32 code) { stop_others(p, code, 0); }

static struct thread *thread_of(HANDLE h)
{
    if (h == PSEUDO_THREAD || h == (HANDLE)-2)
        return k32_self();
    int r = h_ref(h, H_THREAD);
    if (r <= 0) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return &threads[r - 1];
}

/* DllMain(DLL_THREAD_ATTACH/DETACH) of the process's own DLLs */
static void dll_notify(DWORD why)
{
    struct proc *p = cur;
    if (k32_self()->quiet)
        return;
    EnterCriticalSection(&p->loader);   /* no FreeLibrary of another thread meanwhile */
    for (struct module *m = p->mods; m; m = m->next)
        if (m->is_dll && m->entry)
            ((BOOL (WINAPI *)(HINSTANCE, DWORD, LPVOID))m->entry)((HINSTANCE)m->base, why, NULL);
    LeaveCriticalSection(&p->loader);
}

static void user_thread_end(DWORD tid)
{
    for (struct module *m = shared_mods; m; m = m->next)
        if (!stricmp_(m->name, "USER32.DLL")) {
            u32 fn = pe_export(m, "W98RW_UserThreadEnd", 0);
            if (fn)
                ((void (WINAPI *)(DWORD))fn)(tid);
        }
}

/* The end of a stack, as Windows 98 lays it out: 64 KiB of address space
 * below what the thread may use (FS:[8]), and a guard on its last two
 * pages. The first access to the guard is a stack overflow: it opens, the
 * program's handlers are asked (exc.c), and the next time the stack runs
 * out the process ends. The spare part of the 64 KiB under FS:[8] opens
 * with it (our choice: our DLLs, which the handler may call, use more of
 * the caller's stack than Windows'). */
static int stack_access(u32 b, u32 c, int on)
{
    u32 d = (u32)on;
    return !k32_vcall(W98RW_SET_ACCESS, &b, &c, &d, NULL, NULL);
}

/* the guard at the end of a stack; returns what stack_guard is with it */
u32 stack_close_at(u32 end)
{
    return k32_have_vendor() && stack_access(end, STACK_GUARD, 0) ? end : 0;
}

void stack_close(struct thread *t)
{
    u32 g = stack_close_at(t->stack_end);
    if (g)
        t->stack_guard = g;
}

/* 0: no guard, or no memory for the pages */
int stack_open(struct thread *t)
{
    if (!t->stack_guard || !k32_commit(t->stack_end, STACK_GUARD, 1) || !stack_access(t->stack_end, STACK_GUARD, 1))
        return 0;
    t->stack_guard = 0;
    return 1;
}

/* The program protects a page of the running thread's stack, as C
 * runtimes do after an overflow (_resetstkoflw): the guard comes back.
 * Windows 98 moves its guard down from that page as the stack grows; ours
 * is always at the end, where that one stops. */
void stack_guard_again(u32 a)
{
    struct thread *me = k32_self();
    u32 sp = (u32)__builtin_frame_address(0);
    if (me->stack_guard || !me->stack_end || a < me->teb.stack_low || a >= me->teb.stack_top ||
        sp < me->stack_end + STACK_GUARD + 0x1000 || sp >= me->teb.stack_top)
        return;
    k32_commit(me->stack_end, STACK_GUARD, 0);
    stack_close(me);
}

/* Keep the executable's per-thread data just above the stack, in the
 * same reservation. It goes away with the stack, including on failure
 * to start the thread. FS:2Ch is independent of TlsAlloc's slots. */
u32 thread_stack(struct thread *t, u32 size, u32 commit, u32 *handle)
{
    struct proc *p = t->proc;
    if (size < commit || size > 0x7FFF0000u || p->tls_size > 0x7FFF0000u - size)
        return 0;
    u32 extra = (p->tls_size + 0xFFF) & ~0xFFFu;
    if (size > 0x7FFF0000u - p->tls_size - STACK_BELOW)
        return 0;
    u32 st = dpmi_reserve(0, STACK_BELOW + size + extra, handle);
    if (!st)
        return 0;
    st += STACK_BELOW;
    if (!k32_commit(st + size - commit, commit + extra, 1)) {
        dpmi_free(*handle);
        return 0;
    }
    t->teb.stack_low = st;
    t->teb.stack_top = st + size;
    t->stack_end = st - STACK_SPARE;
    if (k32_have_vendor())              /* the rest under it never opens */
        stack_access(st - STACK_BELOW, STACK_BELOW - STACK_SPARE, 0);
    stack_close(t);
    if (extra) {
        t->exe_tls = (void *)(st + size);
        if (p->tls_raw)
            memcpy(t->exe_tls, (void *)p->tls_start, p->tls_raw);
        memset((u8 *)t->exe_tls + p->tls_raw, 0, p->tls_size - p->tls_raw);
        t->teb.tls_array = &t->exe_tls;
    }
    return st;
}

/* a fiber's stack (fiber.c): size bytes from the address returned */
u32 fiber_stack(u32 size, u32 *handle)
{
    u32 st = dpmi_reserve(0, STACK_BELOW + size, handle);
    if (!st)
        return 0;
    st += STACK_BELOW;
    if (!k32_commit(st + size - 0x10000, 0x10000, 1)) {
        dpmi_free(*handle);
        return 0;
    }
    if (k32_have_vendor())
        stack_access(st - STACK_BELOW, STACK_BELOW - STACK_SPARE, 0);
    return st;
}

/* ---------------------------------------------------------- threads */

EXPORT HANDLE WINAPI GetCurrentThread(void) { return PSEUDO_THREAD; }
EXPORT DWORD WINAPI GetCurrentThreadId(void) { return k32_self()->tid; }

static void __attribute__((noreturn, used)) thread_entry(LPTHREAD_START_ROUTINE fn, LPVOID param)
{
    /* Windows 98 starts a new thread's x87 with 53-bit precision (control
     * word 27Fh; the first thread keeps 37Fh) and MXCSR at 1F80h, which
     * the kernel gives every new FPU context. */
    static const WORD cw = 0x27F;
    __asm__ volatile("fninit\n\tfldcw %0" :: "m"(cw));
    dbg_thread_start(k32_self(), (u32)fn);
    dll_notify(DLL_THREAD_ATTACH);
    ExitThread(fn(param));
}

EXPORT HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T size, LPTHREAD_START_ROUTINE fn,
                                  LPVOID param, DWORD flags, LPDWORD id)
{
    (void)sa;
    if (!k32_have_vendor()) {
        SETERR(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    /* at least what the program's header reserves, as on Windows 98 */
    u32 least = exe_stack(cur->exe);
    if (size < least)
        size = least;
    if (size > 0x7FFF0000u) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    size = (size + 0xFFFF) & ~0xFFFFu;
    /* address space; the top 64 KiB are sure to have memory */
    struct thread *t = thread_new(cur);
    u32 h, st = t ? thread_stack(t, size, 0x10000, &h) : 0;
    HANDLE th = st ? h_new(H_THREAD, (u16)(t - threads + 1)) : INVALID_HANDLE_VALUE;
    if (th == INVALID_HANDLE_VALUE) {
        if (t) {
            sel_free(t->fs);
            t->state = T_FREE;
        }
        if (st)
            dpmi_free(h);
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    t->refs = 1;
    t->stack_h = h;
    u32 *sp = (u32 *)(st + size - 16);
    *--sp = (u32)param;
    *--sp = (u32)fn;
    *--sp = 0;                          /* thread_entry's return address */
    u32 eip = (u32)thread_entry, esp = (u32)sp, edx = 0xFFFFFFFFu, esi = t->fs, edi = 0;
    if (k32_vcall(W98RW_THREAD_CREATE, &eip, &esp, &edx, &esi, &edi)) {
        t->state = T_DONE;
        k32_reap_due = 1;
        CloseHandle(th);
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    t->kid = eip;
    thread_prio_apply(t);
    if (flags & CREATE_SUSPENDED) {
        t->suspend = 1;
        u32 k = t->kid, c = 0;
        k32_vcall(W98RW_THREAD_SET_RUNNABLE, &k, &c, NULL, NULL, NULL);
    }
    if (id)
        *id = t->tid;
    return th;
}

EXPORT DECLSPEC_NORETURN VOID WINAPI ExitThread(DWORD code)
{
    u32 wait = K32_WAITS();
    struct thread *me = k32_self();
    int others = 0;
    for (u32 i = 0; i < threads_top; i++)
        if (&threads[i] != me && threads[i].state == T_RUN && threads[i].proc == me->proc)
            others = 1;
    if (!others) {                      /* the last one: the process ends */
        end_ahead(wait);
        ExitProcess(code);
    }
    dll_notify(DLL_THREAD_DETACH);
    user_thread_end(me->tid);
    dbg_thread_exit(code);
    dbg_thread_gone(me);
    me->exit_code = code;
    me->state = T_DONE;
    k32_reap_due = 1;
    obj_wake();                         /* its handle is signalled now */
    u32 b = code;
    k32_vcall(W98RW_THREAD_EXIT, &b, NULL, NULL, NULL, NULL);
    ExitProcess(code);                  /* the host refused: cannot happen */
}

EXPORT BOOL WINAPI TerminateThread(HANDLE h, DWORD code)
{
    struct thread *t = thread_of(h);
    if (!t)
        return FALSE;
    if (t == k32_self())
        ExitThread(code);
    if (t->state != T_RUN)
        return TRUE;
    int others = 0;
    for (u32 i = 0; i < threads_top; i++)
        if (&threads[i] != t && threads[i].state == T_RUN && threads[i].proc == t->proc)
            others = 1;
    if (!others) {                      /* its process's last thread */
        proc_kill(t->proc, code);
        return TRUE;
    }
    kill_kernel_thread(t);
    user_thread_end(t->tid);
    dbg_thread_killed(t, code);
    dbg_thread_gone(t);
    t->exit_code = code;
    t->state = T_DONE;
    k32_reap_due = 1;
    obj_wake();
    return TRUE;
}

EXPORT BOOL WINAPI GetExitCodeThread(HANDLE h, LPDWORD code)
{
    struct thread *t = thread_of(h);
    if (!t)
        return FALSE;
    *code = t->state == T_RUN ? STILL_ACTIVE : t->exit_code;
    return TRUE;
}

static void set_running(struct thread *t, int run)
{
    u32 k = t->kid, c = (u32)run;
    k32_vcall(W98RW_THREAD_SET_RUNNABLE, &k, &c, NULL, NULL, NULL);
}

/* A thread a debugger has stopped (debug.c) runs again only once the
 * debugger lets it go and nobody else has it suspended. */
EXPORT DWORD WINAPI SuspendThread(HANDLE h)
{
    struct thread *t = thread_of(h);
    if (!t || t->state != T_RUN)
        return (DWORD)-1;
    DWORD old = t->suspend++;
    if (!old && !t->dbg_frozen)
        set_running(t, 0);
    return old;
}

EXPORT_TURN DWORD WINAPI ResumeThread(HANDLE h)
{
    struct thread *t = thread_of(h);
    if (!t || t->state != T_RUN)
        return (DWORD)-1;
    DWORD old = t->suspend;
    if (old && !--t->suspend && !t->dbg_frozen) {
        set_running(t, 3);              /* soon, as Windows 98 */
        K32_TURN();
    }
    return old;
}

/* CREATE_SUSPENDED: the new process p loads its program and then waits
 * for ResumeThread before it runs any of it, so that the one who started
 * it can read and change its memory, as on Windows. thread_hold: called
 * by the parent; thread_held: by the child, once its program is there. */
void thread_hold(struct proc *p)
{
    thread_first(p)->suspend = 1;
    p->held = 1;
}

/* a process's first thread (its id is the process's and 1), NULL once
 * nothing keeps it */
struct thread *thread_first(struct proc *p)
{
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state != T_FREE && threads[i].tid == p->pid + 1)
            return &threads[i];
    return NULL;
}

void thread_held(void)
{
    struct thread *me = k32_self();
    if (!me->proc->held)
        return;
    me->proc->held = 2;
    if (me->suspend)
        set_running(me, 0);
}

void thread_freeze(struct thread *t, int on)
{
    t->dbg_frozen = (u8)(on != 0);
    if (!t->suspend)
        set_running(t, !on);
}

/* GetThreadContext / SetThreadContext. Another thread (suspended, as
 * the SDK asks) has its registers in the kernel (vendor 309h). For the
 * calling thread the values are those of the call, as the SDK leaves
 * them undefined. Debug registers: the host does not give hardware
 * breakpoints to programs, so DR0-DR7 are what the thread was last set
 * to (0 at first: no breakpoints, which is what copy protection checks
 * for) and change nothing. */
struct kregs {                          /* struct exc_block of kernel/dpmi.c */
    u32 vec, err, cr2;
    u32 eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    u32 cs, ss, ds, es, fs, gs;
};

static int kregs_io(struct thread *t, struct kregs *b, u32 write)
{
    u32 k = t->kid, w = write, p = (u32)b;
    return k32_vcall(W98RW_THREAD_CONTEXT, &k, &w, &p, NULL, NULL) == 0;
}

EXPORT BOOL WINAPI GetThreadContext(HANDLE h, LPCONTEXT c)
{
    struct thread *t = thread_of(h);
    if (!t || !c) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD f = c->ContextFlags;
    if (t != k32_self() && t->dbg_ctx) {
        /* stopped in an exception for its debugger: that exception's
         * context (debug.c), as the debugger has to see it */
        const CONTEXT *x = t->dbg_ctx;
        if ((f & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
            c->Ebp = x->Ebp; c->Eip = x->Eip; c->SegCs = x->SegCs; c->EFlags = x->EFlags;
            c->Esp = x->Esp; c->SegSs = x->SegSs;
        }
        if ((f & CONTEXT_INTEGER) == CONTEXT_INTEGER) {
            c->Edi = x->Edi; c->Esi = x->Esi; c->Ebx = x->Ebx; c->Edx = x->Edx; c->Ecx = x->Ecx; c->Eax = x->Eax;
        }
        if ((f & CONTEXT_SEGMENTS) == CONTEXT_SEGMENTS) {
            c->SegGs = x->SegGs; c->SegFs = x->SegFs; c->SegEs = x->SegEs; c->SegDs = x->SegDs;
        }
        if ((f & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT)
            c->FloatSave = x->FloatSave;
        if ((f & CONTEXT_DEBUG_REGISTERS) == CONTEXT_DEBUG_REGISTERS) {
            c->Dr0 = t->dr[0]; c->Dr1 = t->dr[1]; c->Dr2 = t->dr[2]; c->Dr3 = t->dr[3];
            c->Dr6 = t->dr[4]; c->Dr7 = t->dr[5];
        }
        return TRUE;
    }
    struct kregs b;
    memset(&b, 0, sizeof b);
    if (t == k32_self()) {
        u16 sel;
        __asm__ volatile("mov %%cs, %0" : "=r"(sel)); b.cs = sel;
        __asm__ volatile("mov %%ss, %0" : "=r"(sel)); b.ss = sel;
        __asm__ volatile("mov %%ds, %0" : "=r"(sel)); b.ds = sel;
        __asm__ volatile("mov %%es, %0" : "=r"(sel)); b.es = sel;
        __asm__ volatile("mov %%fs, %0" : "=r"(sel)); b.fs = sel;
        __asm__ volatile("mov %%gs, %0" : "=r"(sel)); b.gs = sel;
        __asm__ volatile("pushfl; popl %0" : "=r"(b.eflags));
        b.ebp = *(u32 *)__builtin_frame_address(0);
        b.eip = (u32)__builtin_return_address(0);
        b.esp = (u32)__builtin_frame_address(0) + 16;       /* past the return address and 2 arguments */
    } else if (!kregs_io(t, &b, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((f & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        c->Ebp = b.ebp; c->Eip = b.eip; c->SegCs = b.cs; c->EFlags = b.eflags; c->Esp = b.esp; c->SegSs = b.ss;
    }
    if ((f & CONTEXT_INTEGER) == CONTEXT_INTEGER) {
        c->Edi = b.edi; c->Esi = b.esi; c->Ebx = b.ebx; c->Edx = b.edx; c->Ecx = b.ecx; c->Eax = b.eax;
    }
    if ((f & CONTEXT_SEGMENTS) == CONTEXT_SEGMENTS) {
        c->SegGs = b.gs; c->SegFs = b.fs; c->SegEs = b.es; c->SegDs = b.ds;
    }
    if ((f & CONTEXT_DEBUG_REGISTERS) == CONTEXT_DEBUG_REGISTERS) {
        c->Dr0 = t->dr[0]; c->Dr1 = t->dr[1]; c->Dr2 = t->dr[2]; c->Dr3 = t->dr[3];
        c->Dr6 = t->dr[4]; c->Dr7 = t->dr[5];
    }
    if ((f & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT && t == k32_self())
        __asm__ volatile("fnsave %0; frstor %0" : "+m"(c->FloatSave));
    return TRUE;
}

EXPORT BOOL WINAPI SetThreadContext(HANDLE h, const CONTEXT *c)
{
    struct thread *t = thread_of(h);
    if (!t || !c) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD f = c->ContextFlags;
    if ((f & CONTEXT_DEBUG_REGISTERS) == CONTEXT_DEBUG_REGISTERS) {
        t->dr[0] = c->Dr0; t->dr[1] = c->Dr1; t->dr[2] = c->Dr2; t->dr[3] = c->Dr3;
        t->dr[4] = c->Dr6; t->dr[5] = c->Dr7;
        if (c->Dr7 & 0xFF)
            note("k32: SetThreadContext: hardware breakpoints (DR7 %x) are not supported\r\n", (unsigned)c->Dr7);
    }
    int ctl = (f & CONTEXT_CONTROL) == CONTEXT_CONTROL, in = (f & CONTEXT_INTEGER) == CONTEXT_INTEGER;
    if (!ctl && !in)
        return TRUE;
    if (t == k32_self())            /* the caller's own registers: not changed (undefined in the SDK) */
        return TRUE;
    if (t->dbg_ctx) {               /* its exception's context, which it goes on from (debug.c) */
        CONTEXT *x = t->dbg_ctx;
        if (ctl) {
            x->Ebp = c->Ebp; x->Eip = c->Eip; x->EFlags = c->EFlags; x->Esp = c->Esp;
        }
        if (in) {
            x->Edi = c->Edi; x->Esi = c->Esi; x->Ebx = c->Ebx; x->Edx = c->Edx; x->Ecx = c->Ecx; x->Eax = c->Eax;
        }
        return TRUE;
    }
    struct kregs b;
    if (!kregs_io(t, &b, 0))
        return FALSE;
    if (ctl) {
        b.ebp = c->Ebp; b.eip = c->Eip; b.eflags = c->EFlags; b.esp = c->Esp; b.cs = c->SegCs;
    }
    if (in) {
        b.edi = c->Edi; b.esi = c->Esi; b.ebx = c->Ebx; b.edx = c->Edx; b.ecx = c->Ecx; b.eax = c->Eax;
    }
    return kregs_io(t, &b, 1) ? TRUE : FALSE;
}

EXPORT int WINAPI GetThreadPriority(HANDLE h)
{
    struct thread *t = thread_of(h);
    return t ? t->priority : THREAD_PRIORITY_ERROR_RETURN;
}

/* The scheduler's level of a thread, 1-31 as Win32 counts them: its process's
   class gives the base (4 idle, 8 normal, 13 high, 24 realtime), its own
   priority adds -2..+2; idle and time critical go to the ends of the class's
   range (1 and 15, or 16 and 31 for realtime). */
static u32 prio_level(struct thread *t)
{
    DWORD c = t->proc->prio_class;
    int base = c == IDLE_PRIORITY_CLASS ? 4 : c == BELOW_NORMAL_PRIORITY_CLASS ? 6 :
               c == ABOVE_NORMAL_PRIORITY_CLASS ? 10 : c == HIGH_PRIORITY_CLASS ? 13 :
               c == REALTIME_PRIORITY_CLASS ? 24 : 8;
    int lo = base >= 16 ? 16 : 1, hi = base >= 16 ? 31 : 15;
    if (t->priority == THREAD_PRIORITY_IDLE)
        return (u32)lo;
    if (t->priority == THREAD_PRIORITY_TIME_CRITICAL)
        return (u32)hi;
    int l = base + t->priority;
    return (u32)(l < lo ? lo : l > hi ? hi : l);
}

/* tells the kernel (31Dh); also for a thread just made, which starts with its maker's */
void thread_prio_apply(struct thread *t)
{
    u32 k = t->kid, l = prio_level(t);
    k32_vcall(W98RW_THREAD_SET_PRIORITY, &k, &l, NULL, NULL, NULL);
}

EXPORT BOOL WINAPI SetThreadPriority(HANDLE h, int prio)
{
    struct thread *t = thread_of(h);
    if (!t)
        return FALSE;
    if (prio != THREAD_PRIORITY_IDLE && prio != THREAD_PRIORITY_TIME_CRITICAL &&
        (prio < THREAD_PRIORITY_LOWEST || prio > THREAD_PRIORITY_HIGHEST)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    t->priority = prio;
    if (t->state == T_RUN)
        thread_prio_apply(t);
    return TRUE;
}

EXPORT BOOL WINAPI SetThreadPriorityBoost(HANDLE h, BOOL off) { (void)h; (void)off; return TRUE; }
/* one processor: a mask must name it, and the old mask was just it */
EXPORT DWORD_PTR WINAPI SetThreadAffinityMask(HANDLE h, DWORD_PTR m)
{
    (void)h;
    if (!(m & 1)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return 1;
}

void proc_prio_set(struct proc *p, DWORD c)
{
    p->prio_class = c;
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].proc == p)
            thread_prio_apply(&threads[i]);
}

static struct proc *proc_of_h(HANDLE h)
{
    struct proc *p = h == GetCurrentProcess() ? cur : proc_of(h);
    if (!p)
        SETERR(ERROR_INVALID_HANDLE);
    return p;
}

EXPORT BOOL WINAPI SetPriorityClass(HANDLE h, DWORD c)
{
    struct proc *p = proc_of_h(h);
    if (!p)
        return FALSE;
    if (c != IDLE_PRIORITY_CLASS && c != BELOW_NORMAL_PRIORITY_CLASS && c != NORMAL_PRIORITY_CLASS &&
        c != ABOVE_NORMAL_PRIORITY_CLASS && c != HIGH_PRIORITY_CLASS && c != REALTIME_PRIORITY_CLASS) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    proc_prio_set(p, c);
    return TRUE;
}

EXPORT DWORD WINAPI GetPriorityClass(HANDLE h)
{
    struct proc *p = proc_of_h(h);
    return !p ? 0 : p->prio_class ? p->prio_class : NORMAL_PRIORITY_CLASS;
}

EXPORT BOOL WINAPI SwitchToThread(void)
{
    k32_yield();
    return TRUE;
}

EXPORT VOID WINAPI Sleep(DWORD ms) { k32_sleep(ms); }

/* Asynchronous procedure calls (QueueUserAPC): each thread has a short
 * queue; the calls run when the thread waits alertably (SleepEx,
 * WaitFor...ObjectsEx, MsgWaitForMultipleObjectsEx with MWMO_ALERTABLE),
 * which then returns WAIT_IO_COMPLETION. */
static int timer_apcs(void);
static u32 timer_limit(u32 ms, DWORD n, const HANDLE *h, int alertable);

static int run_apcs(void)
{
    struct thread *me = k32_self();
    int n = timer_apcs();
    while (me->napc) {
        PAPCFUNC fn = me->apc[0].fn;
        ULONG_PTR arg = me->apc[0].arg;
        me->napc--;
        memmove(&me->apc[0], &me->apc[1], me->napc * sizeof me->apc[0]);
        fn(arg);
        n++;
    }
    return n;
}

EXPORT_TURN DWORD WINAPI QueueUserAPC(PAPCFUNC fn, HANDLE h, ULONG_PTR arg)
{
    struct thread *t = thread_of(h);
    if (!t || t->state != T_RUN || !fn) {
        SETERR(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (t->napc >= sizeof t->apc / sizeof t->apc[0]) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    t->apc[t->napc].fn = fn;
    t->apc[t->napc].arg = arg;
    t->napc++;
    k32_signal(t->tid);
    K32_TURN();
    return 1;
}

/* W98RW_RunApcs: USER32's alertable MsgWaitForMultipleObjectsEx */
EXPORT DWORD WINAPI W98RW_RunApcs(void) { return (DWORD)run_apcs(); }

EXPORT DWORD WINAPI SleepEx(DWORD ms, BOOL a)
{
    if (!a || !ms) {
        /* A zero timeout still gives a ready thread a turn. Check
         * queued APCs first, as for a longer alertable sleep. */
        if (a && run_apcs())
            return WAIT_IO_COMPLETION;
        Sleep(ms);
        return 0;
    }
    DWORD end = GetTickCount() + ms;
    for (;;) {
        if (run_apcs())
            return WAIT_IO_COMPLETION;
        DWORD now = GetTickCount();
        if (ms != INFINITE && (int)(now - end) >= 0)
            return 0;
        /* a timer this thread set wakes it for its completion routine */
        k32_wait(timer_limit(ms == INFINITE || end - now > 1000 ? 1000 : end - now, 0, NULL, 1), 0);
    }
}

/* -------------------------------------------------------------- TLS */

EXPORT DWORD WINAPI TlsAlloc(void)
{
    struct proc *p = cur;
    for (u32 i = 0; i < TLS_SLOTS; i++)
        if (!p->tls_used[i]) {
            p->tls_used[i] = 1;
            for (u32 k = 0; k < threads_top; k++)
                if (threads[k].state != T_FREE && threads[k].proc == p)
                    threads[k].tls[i] = NULL;
            return i;
        }
    SETERR(ERROR_NO_MORE_ITEMS);
    return TLS_OUT_OF_INDEXES;
}

EXPORT BOOL WINAPI TlsFree(DWORD i) { if (i >= TLS_SLOTS) return FALSE; cur->tls_used[i] = 0; return TRUE; }
EXPORT LPVOID WINAPI TlsGetValue(DWORD i) { SETERR(0); return i < TLS_SLOTS ? k32_self()->tls[i] : NULL; }
EXPORT BOOL WINAPI TlsSetValue(DWORD i, LPVOID v) { if (i >= TLS_SLOTS) return FALSE; k32_self()->tls[i] = v; return TRUE; }

/* ------------------------------------------------- interlocked calls */

/* the SDK headers map these to compiler intrinsics */
#undef InterlockedIncrement
#undef InterlockedDecrement
#undef InterlockedExchange
#undef InterlockedExchangeAdd
#undef InterlockedCompareExchange

EXPORT LONG WINAPI InterlockedIncrement(LONG volatile *p)
{
    LONG v = 1;
    __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) :: "memory", "cc");
    return v + 1;
}

EXPORT LONG WINAPI InterlockedDecrement(LONG volatile *p)
{
    LONG v = -1;
    __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) :: "memory", "cc");
    return v - 1;
}

EXPORT LONG WINAPI InterlockedExchange(LONG volatile *p, LONG v)
{
    __asm__ volatile("xchgl %0, %1" : "+r"(v), "+m"(*p) :: "memory");
    return v;
}

EXPORT LONG WINAPI InterlockedExchangeAdd(LONG volatile *p, LONG v)
{
    __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) :: "memory", "cc");
    return v;
}

/* CMPXCHG is a 486 instruction: fine on every target */
EXPORT LONG WINAPI InterlockedCompareExchange(LONG volatile *p, LONG v, LONG cmp)
{
    LONG old = cmp;
    __asm__ volatile("lock cmpxchgl %2, %1" : "+a"(old), "+m"(*p) : "r"(v) : "memory", "cc");
    return old;
}

/* -------------------------------------------------- critical sections */

static int thread_alive(DWORD tid)
{
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].tid == tid)
            return 1;
    return 0;
}

EXPORT VOID WINAPI InitializeCriticalSection(LPCRITICAL_SECTION cs) { memset(cs, 0, sizeof *cs); cs->LockCount = -1; }
EXPORT BOOL WINAPI InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD n) { (void)n; InitializeCriticalSection(cs); return TRUE; }
EXPORT VOID WINAPI DeleteCriticalSection(LPCRITICAL_SECTION cs) { (void)cs; }

static int cs_take(LPCRITICAL_SECTION cs)
{
    DWORD me = k32_self()->tid;
    DWORD own = (DWORD)(u32)cs->OwningThread;
    if (own == me) {
        cs->RecursionCount++;
        cs->LockCount++;
        return 1;
    }
    if (own && thread_alive(own))
        return 0;
    cs->OwningThread = (HANDLE)me;  /* free, or its owner has ended */
    cs->RecursionCount = 1;
    cs->LockCount = 0;
    return 1;
}

/* A thread that finds it taken is not run until the owner leaves it
 * (cs_signal). It looks again after CS_SLICE ms at the latest: the owner
 * may have ended, or memory with the section in it was written over. */
#define CS_SLICE 20
static u32 cs_waiters, wait_count;
EXPORT VOID WINAPI EnterCriticalSection(LPCRITICAL_SECTION cs)
{
    if (cs_take(cs))
        return;
    struct thread *me = k32_self();
    u32 no = ++wait_count;
    do {
        void *outer = me->cs_wait;      /* a message sent to it is handled in k32_wait */
        me->cs_wait = cs;
        me->wait_no = no;
        cs_waiters++;
        k32_wait(CS_SLICE, 0);
        cs_waiters--;
        me->cs_wait = outer;
    } while (!cs_take(cs));
}

/* the first of the threads of the highest priority that wait for cs goes on */
static void cs_signal(LPCRITICAL_SECTION cs)
{
    struct thread *best = NULL;
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->state != T_RUN || t->cs_wait != cs || (t->proc != cur && (u32)cs < SHARED_ARENA))
            continue;
        u32 p = prio_level(t), b = best ? prio_level(best) : 0;
        if (p > b || (p == b && (int)(t->wait_no - best->wait_no) < 0))
            best = t;
    }
    if (best)
        k32_signal(best->tid);
}

EXPORT BOOL WINAPI TryEnterCriticalSection(LPCRITICAL_SECTION cs) { return cs_take(cs); }

EXPORT_TURN VOID WINAPI LeaveCriticalSection(LPCRITICAL_SECTION cs)
{
    if ((DWORD)(u32)cs->OwningThread != k32_self()->tid || cs->RecursionCount <= 0)
        return;
    cs->LockCount--;
    if (!--cs->RecursionCount) {
        cs->OwningThread = NULL;
        cs->LockCount = -1;
        if (cs_waiters) {
            cs_signal(cs);
            K32_TURN();
        }
    }
}

/* ----------------------------------------- events, mutexes, semaphores */

/* they grow on demand (dyntab.h) up to MAX_OBJ: a handle's reference is 16 bits */
#define MAX_OBJ 4096
struct kobj {
    u8 type, manual, signaled;
    u32 refs;
    LONG count, max;
    struct thread *owner;           /* a mutex's */
    u32 rec;
    /* a waitable timer's (H_TIMER; manual: a manual-reset timer) */
    u8 armed;                       /* SetWaitableTimer'd: it fires at due */
    u8 apc_due;                     /* it fired: its completion routine waits for apc_tid */
    u32 due, period;                /* GetTickCount ms; period 0: once */
    u32 fired;                      /* when it last fired (ms) */
    u32 apc_tid;                    /* the thread that set it, which runs the routine */
    PTIMERAPCROUTINE apc_fn;
    void *apc_arg;
    u8 named;                       /* its name is in names[] */
};
static struct dyntab ko_tab = DYNTAB_INIT(struct kobj, MAX_OBJ);
static struct dyntab nm_tab = DYNTAB_INIT(char[OBJ_NAME + 1], MAX_OBJ);  /* their names, by the same index */
#define names ((char (*)[OBJ_NAME + 1])nm_tab.base)
#define objs ((struct kobj *)ko_tab.base)
static u32 ko_low;                  /* no object below this one is free */
static u32 ntimers;                 /* waitable timers that exist (none: no timer work in waits) */
/* what the kernel's VWIN32 reads through a ring-0 handle (OpenVxDHandle) */
_Static_assert(H_EVENT == 6 && __builtin_offsetof(struct kobj, signaled) == 2, "ring-0 event layout");

void obj_addref(u8 type, u16 ref)
{
    if (!ref)
        return;
    if (type == H_MAP)
        map_addref(ref);
    else if (type == H_PIPE)
        pipe_addref(ref);
    else if (type >= H_SLOT)
        slot_addref(type, ref);
    else if (type == H_THREAD)
        threads[ref - 1].refs++;
    else
        objs[ref - 1].refs++;
}

void obj_release(u8 type, u16 ref)
{
    if (!ref)
        return;
    if (type == H_MAP) {
        map_release(ref);
        return;
    }
    if (type == H_PIPE) {
        pipe_release(ref);
        return;
    }
    if (type >= H_SLOT) {
        slot_release(type, ref);
        return;
    }
    if (type == H_THREAD) {
        struct thread *t = &threads[ref - 1];
        if (t->refs)
            t->refs--;
        if (!t->refs && t->state == T_DONE && !t->fs && !t->stack_h)
            t->state = T_FREE;
        return;
    }
    struct kobj *o = &objs[ref - 1];
    if (o->refs && !--o->refs) {
        if (o->type == H_TIMER)
            ntimers--;              /* closing it cancels it */
        o->type = 0;
        if (ref - 1u < ko_low)
            ko_low = ref - 1u;
    }
}

/* a W name in ANSI; one that is too long stays too long */
static void name_of(char d[OBJ_NAME + 2], LPCWSTR w)
{
    u32 i = 0;
    for (; w[i] && i < OBJ_NAME + 1; i++)
        d[i] = w[i] < 128 ? (char)w[i] : '_';
    d[i] = 0;
}

/* Names as on Windows 98 SE (APIPROBE, group owner): up to 260 characters,
 * upper and lower case differ, and events, mutexes, semaphores, timers and
 * file mappings share them. An empty name is no name. */
int same_name(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

int name_fits(LPCSTR name)
{
    if (!name || strlen(name) <= OBJ_NAME)
        return 1;
    SETERR(ERROR_INVALID_NAME);
    return 0;
}

static int ko_find(LPCSTR name)
{
    for (u32 i = 0; i < ko_tab.cap; i++)
        if (objs[i].type && objs[i].named && same_name(names[i], name))
            return (int)i;
    return -1;
}

int obj_has_name(LPCSTR name)
{
    return ko_find(name) >= 0;
}

/* a new object, or the existing one of that name (ERROR_ALREADY_EXISTS) */
static HANDLE obj_create(u8 type, LPCSTR name, struct kobj **out)
{
    *out = NULL;
    if (!name_fits(name))
        return NULL;
    if (name && !*name)
        name = NULL;
    if (name) {
        int at = ko_find(name);
        if (at >= 0 ? objs[at].type != type : map_has_name(name)) {
            SETERR(ERROR_INVALID_HANDLE);
            return NULL;
        }
        if (at >= 0) {
            HANDLE h = h_new(type, (u16)(at + 1));
            if (h == INVALID_HANDLE_VALUE) {
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return NULL;
            }
            objs[at].refs++;
            SETERR(ERROR_ALREADY_EXISTS);
            return h;
        }
    }
    u32 i = ko_low;
    while (i < ko_tab.cap && objs[i].type)
        i++;
    if ((i < ko_tab.cap || tab_grow(&ko_tab, i + 1)) && (!name || tab_grow(&nm_tab, i + 1))) {
        HANDLE h = h_new(type, (u16)(i + 1));
        if (h != INVALID_HANDLE_VALUE) {
            memset(&objs[i], 0, sizeof objs[i]);
            objs[i].type = type;
            objs[i].refs = 1;
            ko_low = i + 1;
            if (name) {
                strcpy_(names[i], name);
                objs[i].named = 1;
            }
            *out = &objs[i];
            SETERR(0);
            return h;
        }
    }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

static HANDLE obj_open(u8 type, LPCSTR name)
{
    if (!name_fits(name))
        return NULL;
    int at = name && *name ? ko_find(name) : -1;
    if (at < 0 || objs[at].type != type) {
        /* no such name: error 123, not 2 (Windows 98 SE) */
        SETERR(at >= 0 || (name && *name && map_has_name(name)) ? ERROR_INVALID_HANDLE : ERROR_INVALID_NAME);
        return NULL;
    }
    HANDLE h = h_new(type, (u16)(at + 1));
    if (h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return NULL;
    }
    objs[at].refs++;
    return h;
}

static struct kobj *obj_of(HANDLE h, u8 type)
{
    int r = h_ref(h, type);
    if (r <= 0) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return &objs[r - 1];
}

EXPORT HANDLE WINAPI CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL init, LPCSTR name)
{
    (void)sa;
    struct kobj *o;
    HANDLE h = obj_create(H_EVENT, name, &o);
    if (h && o) {
        o->manual = manual != 0;
        o->signaled = init != 0;
    }
    return h;
}

EXPORT HANDLE WINAPI CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL init, LPCWSTR name)
{
    char n[OBJ_NAME + 2];
    if (name)
        name_of(n, name);
    return CreateEventA(sa, manual, init, name ? n : NULL);
}

static void obj_signal(struct kobj *o, u32 n);

EXPORT HANDLE WINAPI OpenEventA(DWORD acc, BOOL inh, LPCSTR name) { (void)acc; (void)inh; return obj_open(H_EVENT, name); }

EXPORT_TURN BOOL WINAPI SetEvent(HANDLE h)
{
    struct kobj *o = obj_of(h, H_EVENT);
    if (!o)
        return FALSE;
    o->signaled = 1;
    obj_signal(o, o->manual ? 0 : 1);
    K32_TURN();
    return TRUE;
}

/* A ring-0 handle for an event, for a VxD's VWIN32 calls: the event
 * object's flat address (it starts with type, manual, signalled; the
 * kernel's VWIN32 checks the type and sets or clears the signalled byte,
 * kernel/vxdsys.c). It stays valid while the event exists; 0 for anything
 * that is not an event. */
EXPORT DWORD WINAPI OpenVxDHandle(HANDLE h)
{
    int r = h_ref(h, H_EVENT);
    if (r <= 0) {
        SETERR(ERROR_INVALID_HANDLE);
        return 0;
    }
    return (DWORD)&objs[r - 1];
}

EXPORT BOOL WINAPI ResetEvent(HANDLE h)
{
    struct kobj *o = obj_of(h, H_EVENT);
    if (!o)
        return FALSE;
    o->signaled = 0;
    return TRUE;
}

/* the waiting threads run once with it set (our choice: a turn round all
 * threads, which the waiters it woke are among), then it is reset */
EXPORT BOOL WINAPI PulseEvent(HANDLE h)
{
    struct kobj *o = obj_of(h, H_EVENT);
    if (!o)
        return FALSE;
    o->signaled = 1;
    obj_signal(o, 0);
    for (u32 i = 0; i < threads_top; i++)     /* a turn round the threads */
        k32_yield();
    o->signaled = 0;
    return TRUE;
}

EXPORT HANDLE WINAPI CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL own, LPCSTR name)
{
    (void)sa;
    struct kobj *o;
    HANDLE h = obj_create(H_MUTEX, name, &o);
    if (h && o && own) {
        o->owner = k32_self();
        o->rec = 1;
    }
    return h;
}

EXPORT HANDLE WINAPI CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL own, LPCWSTR name)
{
    char n[OBJ_NAME + 2];
    if (name)
        name_of(n, name);
    return CreateMutexA(sa, own, name ? n : NULL);
}

EXPORT HANDLE WINAPI OpenMutexA(DWORD acc, BOOL inh, LPCSTR name) { (void)acc; (void)inh; return obj_open(H_MUTEX, name); }

EXPORT_TURN BOOL WINAPI ReleaseMutex(HANDLE h)
{
    struct kobj *o = obj_of(h, H_MUTEX);
    if (!o)
        return FALSE;
    if (o->owner != k32_self() || !o->rec) {
        SETERR(ERROR_NOT_OWNER);
        return FALSE;
    }
    if (!--o->rec) {
        o->owner = NULL;
        obj_signal(o, 1);
    }
    K32_TURN();
    return TRUE;
}

EXPORT HANDLE WINAPI CreateSemaphoreA(LPSECURITY_ATTRIBUTES sa, LONG init, LONG max, LPCSTR name)
{
    (void)sa;
    if (max <= 0 || init < 0 || init > max) {
        SETERR(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    struct kobj *o;
    HANDLE h = obj_create(H_SEM, name, &o);
    if (h && o) {
        o->count = init;
        o->max = max;
    }
    return h;
}

EXPORT HANDLE WINAPI CreateSemaphoreW(LPSECURITY_ATTRIBUTES sa, LONG init, LONG max, LPCWSTR name)
{
    char n[OBJ_NAME + 2];
    if (name)
        name_of(n, name);
    return CreateSemaphoreA(sa, init, max, name ? n : NULL);
}

EXPORT HANDLE WINAPI OpenSemaphoreA(DWORD acc, BOOL inh, LPCSTR name) { (void)acc; (void)inh; return obj_open(H_SEM, name); }

EXPORT_TURN BOOL WINAPI ReleaseSemaphore(HANDLE h, LONG n, LPLONG prev)
{
    struct kobj *o = obj_of(h, H_SEM);
    if (!o)
        return FALSE;
    if (n <= 0 || o->count + n > o->max) {
        SETERR(ERROR_TOO_MANY_POSTS);
        return FALSE;
    }
    if (prev)
        *prev = o->count;
    o->count += n;
    obj_signal(o, (u32)n);
    K32_TURN();
    return TRUE;
}

/* ---------------------------------------------------- waitable timers */

/* A waitable timer is signalled when its due time comes; a periodic one
 * again every period ms. A manual-reset (notification) timer stays
 * signalled until it is set again; a synchronization timer releases one
 * waiter and resets. With a completion routine, the routine runs in the
 * thread that set the timer, in its next alertable wait (SleepEx,
 * WaitFor...ObjectsEx, MsgWaitForMultipleObjectsEx with MWMO_ALERTABLE),
 * once per firing it has not run for yet, as QueueUserAPC's calls do.
 *
 * Nothing runs when a timer comes due: its state is brought up to date
 * whenever somebody looks (timer_update), and a thread that waits for a
 * timer, or for a completion routine of its own, waits no longer than
 * until that timer's due time (timer_limit). The clock is GetTickCount's
 * millisecond count. */

#define TIMER_MAX_MS 0x7FFFFFFFu        /* about 24.8 days: the furthest a due time can be */

static void timer_update(struct kobj *o, u32 now)
{
    if (!o->armed || (int)(now - o->due) < 0)
        return;
    o->signaled = 1;
    o->fired = o->due;
    if (o->apc_fn)
        o->apc_due = 1;                 /* missed firings make one call, not a burst */
    if (o->period) {
        u32 late = now - o->due;        /* skip the periods that passed meanwhile */
        o->due += (late / o->period + 1) * o->period;
    } else
        o->armed = 0;
}

static u32 ms_of_100ns(u64 t)
{
    u64 ms = (t + 9999) / 10000;        /* not before the time asked for */
    return ms > TIMER_MAX_MS ? TIMER_MAX_MS : (u32)ms;
}

/* the completion routines of this thread's timers that fired */
static int timer_apcs(void)
{
    if (!ntimers)
        return 0;
    u32 tid = k32_self()->tid, now = GetTickCount();
    int n = 0;
    for (u32 i = 0; i < ko_tab.cap; i++) {
        struct kobj *o = &objs[i];
        if (o->type != H_TIMER || o->apc_tid != tid)
            continue;
        timer_update(o, now);
        if (!o->apc_due)
            continue;
        o->apc_due = 0;
        /* the UTC time at which it fired, as Windows passes it */
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        u64 t = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
        t -= (u64)(GetTickCount() - o->fired) * 10000;
        o->apc_fn(o->apc_arg, (DWORD)t, (DWORD)(t >> 32));
        n++;
        now = GetTickCount();
    }
    return n;
}

/* ms, cut to when the first of the timers in h (and, alertable, of
 * the timers whose completion routine this thread runs) comes due */
static u32 timer_limit(u32 ms, DWORD n, const HANDLE *h, int alertable)
{
    if (!ntimers)
        return ms;
    u32 now = GetTickCount();
    for (DWORD k = 0; k < n; k++) {
        int r = h_ref(h[k], H_TIMER);
        if (r > 0 && objs[r - 1].armed) {
            u32 left = (int)(objs[r - 1].due - now) > 0 ? objs[r - 1].due - now : 0;
            if (left < ms)
                ms = left;
        }
    }
    if (alertable) {
        u32 tid = k32_self()->tid;
        for (u32 i = 0; i < ko_tab.cap; i++) {
            struct kobj *o = &objs[i];
            if (o->type != H_TIMER || o->apc_tid != tid || !o->apc_fn || !o->armed)
                continue;
            u32 left = (int)(o->due - now) > 0 ? o->due - now : 0;
            if (left < ms)
                ms = left;
        }
    }
    return ms;
}

EXPORT HANDLE WINAPI CreateWaitableTimerA(LPSECURITY_ATTRIBUTES sa, BOOL manual, LPCSTR name)
{
    (void)sa;
    struct kobj *o;
    HANDLE h = obj_create(H_TIMER, name, &o);
    if (h && o) {
        o->manual = manual != 0;
        ntimers++;
    }
    return h;
}

EXPORT HANDLE WINAPI CreateWaitableTimerW(LPSECURITY_ATTRIBUTES sa, BOOL manual, LPCWSTR name)
{
    char n[OBJ_NAME + 2];
    if (name)
        name_of(n, name);
    return CreateWaitableTimerA(sa, manual, name ? n : NULL);
}

EXPORT HANDLE WINAPI OpenWaitableTimerA(DWORD acc, BOOL inh, LPCSTR name) { (void)acc; (void)inh; return obj_open(H_TIMER, name); }

EXPORT HANDLE WINAPI OpenWaitableTimerW(DWORD acc, BOOL inh, LPCWSTR name)
{
    char n[OBJ_NAME + 2];
    if (name)
        name_of(n, name);
    return OpenWaitableTimerA(acc, inh, name ? n : NULL);
}

/* due: in 100 ns units, negative: from now, positive: an absolute UTC
 * FILETIME. Setting a timer cancels what it was set to before and makes
 * it not signalled. A resume from a power-saving state is not done: the
 * call succeeds with ERROR_NOT_SUPPORTED, as Windows says it does there. */
EXPORT BOOL WINAPI SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period,
                                    PTIMERAPCROUTINE fn, LPVOID arg, BOOL resume)
{
    struct kobj *o = obj_of(h, H_TIMER);
    if (!o)
        return FALSE;
    if (!due || period < 0) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    u32 ms;
    if (due->QuadPart < 0)
        ms = ms_of_100ns((u64)-due->QuadPart);
    else {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        u64 now = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
        ms = (u64)due->QuadPart > now ? ms_of_100ns((u64)due->QuadPart - now) : 0;
    }
    o->signaled = 0;
    o->apc_due = 0;
    o->due = GetTickCount() + ms;
    o->period = (u32)period;
    o->apc_fn = fn;
    o->apc_arg = arg;
    o->apc_tid = fn ? k32_self()->tid : 0;
    o->armed = 1;
    obj_signal(o, 0);                   /* waiters cut their wait to the new due time */
    if (resume)
        SETERR(ERROR_NOT_SUPPORTED);
    return TRUE;
}

/* stops it, with a completion routine not run yet; it stays signalled
 * if it was */
EXPORT BOOL WINAPI CancelWaitableTimer(HANDLE h)
{
    struct kobj *o = obj_of(h, H_TIMER);
    if (!o)
        return FALSE;
    timer_update(o, GetTickCount());    /* a due time that passed still counts */
    o->armed = 0;
    o->apc_due = 0;
    return TRUE;
}

/* ------------------------------------------------------------- waits */

#define OBJ_SLICE 50                    /* ms a blocked wait looks again at most */
static u32 obj_waiters;                 /* threads blocked in WaitForMultipleObjects */

/* What a thread waits for, so that a signal wakes only those it is for:
 * the others would take the CPU from this one just to wait again. */
static void obj_waits(struct thread *me, DWORD n, const HANDLE *h, BOOL all)
{
    static const u8 types[] = { H_EVENT, H_MUTEX, H_SEM, H_TIMER };
    me->obj_n = (u8)n;
    me->obj_all = all != 0;
    for (DWORD i = 0; n <= OBJ_REFS && i < n; i++) {
        int r = -1;
        for (u32 k = 0; k < sizeof types && r <= 0; k++)
            r = h_ref(h[i], types[k]);
        me->obj_ref[i] = r > 0 ? (u16)r : OBJ_ENDS;
    }
}

/* whether t can go on, or has to look, now that object ref was signalled
 * (OBJ_ENDS: a process or thread ended, which may have owned a mutex) */
static int obj_for(const struct thread *t, u16 ref)
{
    int mine = 0;
    if (t->obj_n > OBJ_REFS)
        return 1;
    for (u32 i = 0; i < t->obj_n; i++) {
        u16 r = t->obj_ref[i];
        const struct kobj *o = r == OBJ_ENDS ? NULL : &objs[r - 1];
        mine |= r == ref || (ref == OBJ_ENDS && o->type == H_MUTEX);
        if (t->obj_all && o && (o->type == H_MUTEX ? o->owner && o->owner != t && o->owner->state == T_RUN :
                                o->type == H_SEM ? o->count <= 0 : o->type == H_EVENT && !o->signaled))
            return 0;
    }
    return mine;
}

/* o was signalled for n waiting threads (0: for all): they look again, on
 * Windows 98 by priority and then in the order in which they came. One that
 * waits for other objects too is not counted: it may go on by another. */
static void obj_signal(struct kobj *o, u32 n)
{
    if (!obj_waiters)
        return;
    u16 ref = (u16)(o - objs + 1);
    u32 all = !n;
    while (all || n) {
        struct thread *best = NULL;
        for (u32 i = 0; i < threads_top; i++) {
            struct thread *t = &threads[i];
            if (t->state != T_RUN || !t->obj_wait || t->obj_told || !obj_for(t, ref))
                continue;
            u32 p = prio_level(t), b = best ? prio_level(best) : 0;
            if (p > b || (p == b && (int)(t->wait_no - best->wait_no) < 0))
                best = t;
        }
        if (!best)
            return;
        best->obj_told = 1;
        k32_signal(best->tid);
        if (best->obj_n == 1)
            n--;
    }
}

/* a process or thread ended: those that wait for one look again */
void obj_wake(void)
{
    if (!obj_waiters)
        return;
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].obj_wait && obj_for(&threads[i], OBJ_ENDS))
            k32_signal(threads[i].tid);
}

/* 1: signalled (taken when take), 2: an abandoned mutex, 0: not, -1: bad */
static int sig(HANDLE h, int take)
{
    if (h == GetCurrentProcess() || h == PSEUDO_THREAD)
        return 0;                       /* never signalled while we run */
    u32 i = (u32)h / 4;
    int r;
    if ((r = h_ref(h, H_PROC)) >= 0) {
        (void)i;
        return !r || procs[r - 1].state != P_RUN;
    }
    if ((r = h_ref(h, H_THREAD)) > 0)
        return threads[r - 1].state != T_RUN;
    if ((r = h_ref(h, H_EVENT)) > 0) {
        struct kobj *o = &objs[r - 1];
        if (!o->signaled)
            return 0;
        if (take && !o->manual)
            o->signaled = 0;
        return 1;
    }
    if ((r = h_ref(h, H_MUTEX)) > 0) {
        struct kobj *o = &objs[r - 1];
        struct thread *me = k32_self();
        int abandoned = o->owner && o->owner != me && o->owner->state != T_RUN;
        if (o->owner && o->owner != me && !abandoned)
            return 0;
        if (take) {
            if (abandoned)
                o->rec = 0;
            o->owner = me;
            o->rec++;
        }
        return abandoned ? 2 : 1;
    }
    if ((r = h_ref(h, H_TIMER)) > 0) {
        struct kobj *o = &objs[r - 1];
        timer_update(o, GetTickCount());
        if (!o->signaled)
            return 0;
        if (take && !o->manual)
            o->signaled = 0;
        return 1;
    }
    if ((r = h_ref(h, H_SEM)) > 0) {
        struct kobj *o = &objs[r - 1];
        if (o->count <= 0)
            return 0;
        if (take)
            o->count--;
        return 1;
    }
    if (h_ref(h, H_FILE) >= 0 || h_ref(h, H_CON) >= 0)
        return 1;                       /* files and the console: always (our choice) */
    return -1;
}

static DWORD wait_objs(DWORD n, const HANDLE *h, BOOL all, DWORD ms, BOOL alertable)
{
    if (!n || n > MAXIMUM_WAIT_OBJECTS) {
        SETERR(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    for (DWORD i = 0; i < n; i++)
        if (sig(h[i], 0) < 0) {
            SETERR(ERROR_INVALID_HANDLE);
            return WAIT_FAILED;
        }
    DWORD end = GetTickCount() + ms;
    u32 no = 0;
    for (;;) {
        if (alertable && run_apcs())
            return WAIT_IO_COMPLETION;
        if (all) {
            int ok = 1, ab = 0;
            for (DWORD i = 0; i < n && ok; i++)
                ok = sig(h[i], 0) > 0;
            if (ok) {
                for (DWORD i = 0; i < n; i++)
                    ab |= sig(h[i], 1) == 2;
                return ab ? WAIT_ABANDONED_0 : WAIT_OBJECT_0;
            }
        } else {
            for (DWORD i = 0; i < n; i++) {
                int s = sig(h[i], 1);
                if (s > 0)
                    return (s == 2 ? WAIT_ABANDONED_0 : WAIT_OBJECT_0) + i;
            }
        }
        DWORD now = GetTickCount();
        if (ms != INFINITE && (int)(now - end) >= 0)
            return WAIT_TIMEOUT;
        /* blocked, not polling: the thread runs again when something it
         * may wait for is signalled (obj_signal) or after OBJ_SLICE ms at
         * most, for what changes without telling (a handle of a file is
         * always signalled, a process or thread that ended, an event a
         * VxD set from ring 0 wakes all, see the kernel). A thread that
         * polled here kept a CPU-bound program's other threads from
         * their turn (Need for Speed III's timer thread). Nothing runs
         * between the check above and the wait: system DLLs are not
         * preempted. */
        u32 slice = OBJ_SLICE;
        if (ms != INFINITE && end - now < slice)
            slice = end - now;
        slice = timer_limit(slice, n, h, alertable);
        struct thread *me = k32_self();
        if (!no)
            no = ++wait_count;
        obj_waits(me, n, h, all);       /* each time: a message handled in k32_wait may have waited too */
        me->obj_wait = 1;
        me->obj_told = 0;
        me->wait_no = no;
        obj_waiters++;
        k32_wait(slice, 0);
        obj_waiters--;
        me->obj_wait = 0;
    }
}

EXPORT DWORD WINAPI WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms)
{
    return wait_objs(n, h, all, ms, FALSE);
}
EXPORT DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) { return wait_objs(1, &h, FALSE, ms, FALSE); }
EXPORT DWORD WINAPI WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL a) { return wait_objs(1, &h, FALSE, ms, a); }
EXPORT DWORD WINAPI WaitForMultipleObjectsEx(DWORD n, const HANDLE *h, BOOL all, DWORD ms, BOOL a)
{
    return wait_objs(n, h, all, ms, a);
}

/* ------------------------------------------- directory change notification
 * FindFirstChangeNotification gives a manual-reset event. It is set when a
 * call through KERNEL32 creates, deletes, renames or opens for writing a
 * file in the directory (or below it), and by every such call that goes to
 * DOS, whose paths are not looked at. Coarser than Windows 98, which looks
 * at the filter too, but a notification only tells a program to look
 * again, so an extra one costs a directory read. */
#define MAX_CHN 32
static struct {
    u16 ref;
    u8 sub;
    u32 pid;
    char dir[70];               /* as kio_path writes it (8.3 names); "": any */
} chn[MAX_CHN];

/* Is the file path (kio_path's) in directory dir, or with sub below it?
 * In doubt it is: ".." in the path, a SUBST drive, a long name. */
static int chn_covers(const char *dir, int sub, const char *path)
{
    if (!dir[0])
        return 1;
    if ((dir[0] ^ path[0]) & ~0x20)
        return drive_subst((u32)((dir[0] | 0x20) - 'a'), NULL, NULL) || drive_subst((u32)((path[0] | 0x20) - 'a'), NULL, NULL);
    for (const char *p = path; *p; p++)
        if ((*p == '\\' || *p == '/') && p[1] == '.')
            return 1;
    const char *d = dir + 2, *p = path + 2;
    for (;;) {
        while (*d == '\\' || *d == '/') d++;
        while (*p == '\\' || *p == '/') p++;
        if (!*d)
            break;
        int same = 1, short_d = 0, short_p = 0;
        while ((*d && *d != '\\' && *d != '/') || (*p && *p != '\\' && *p != '/')) {
            char x = *d && *d != '\\' && *d != '/' ? *d++ : 0, y = *p && *p != '\\' && *p != '/' ? *p++ : 0;
            short_d |= x == '~';
            short_p |= y == '~';
            if (x >= 'a' && x <= 'z') x -= 32;
            if (y >= 'a' && y <= 'z') y -= 32;
            if (x != y && !(x & y & 0x80))      /* (another case of a national letter) */
                same = 0;
        }
        if (!same && short_d == short_p)
            return 0;
    }
    if (sub)
        return 1;
    while (*p && *p != '\\' && *p != '/') p++;
    return !*p;
}

EXPORT HANDLE WINAPI FindFirstChangeNotificationA(LPCSTR path, BOOL sub, DWORD filter)
{
    char full[KIO_PATH];
    DWORD a = path ? GetFileAttributesA(path) : INVALID_FILE_ATTRIBUTES;
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) {
        SETERR(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (!filter) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    int i = 0;
    while (i < MAX_CHN && chn[i].ref && k32_proc_alive(chn[i].pid))
        i++;
    if (i == MAX_CHN) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return INVALID_HANDLE_VALUE;
    }
    if (chn[i].ref)
        obj_release(H_EVENT, chn[i].ref);   /* its process is gone */
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, NULL);
    int r = h ? h_ref(h, H_EVENT) : -1;
    if (r <= 0)
        return INVALID_HANDLE_VALUE;
    obj_addref(H_EVENT, (u16)r);
    chn[i].ref = (u16)r;
    chn[i].pid = GetCurrentProcessId();
    chn[i].sub = sub != 0;
    chn[i].dir[0] = 0;
    if (kio_path(path, full) && strlen(full) < sizeof chn[i].dir)
        strcpy_(chn[i].dir, full);
    return h;
}

static int chn_of(HANDLE h)
{
    int r = h_ref(h, H_EVENT);
    for (int i = 0; r > 0 && i < MAX_CHN; i++)
        if (chn[i].ref == r && chn[i].pid == GetCurrentProcessId())
            return i;
    SETERR(ERROR_INVALID_HANDLE);
    return -1;
}

EXPORT BOOL WINAPI FindNextChangeNotification(HANDLE h)
{
    return chn_of(h) >= 0 && ResetEvent(h);
}

EXPORT BOOL WINAPI FindCloseChangeNotification(HANDLE h)
{
    int i = chn_of(h);
    if (i < 0)
        return FALSE;
    obj_release(H_EVENT, chn[i].ref);
    chn[i].ref = 0;
    return CloseHandle(h);
}

void k32_files_changed(const char *path)
{
    for (int i = 0; i < MAX_CHN; i++)
        if (chn[i].ref) {
            if (!k32_proc_alive(chn[i].pid)) {
                obj_release(H_EVENT, chn[i].ref);
                chn[i].ref = 0;
                continue;
            }
            if (objs[chn[i].ref - 1].signaled || (path && !chn_covers(chn[i].dir, chn[i].sub, path)))
                continue;
            objs[chn[i].ref - 1].signaled = 1;
            obj_signal(&objs[chn[i].ref - 1], 0);
        }
}

EXPORT BOOL WINAPI DuplicateHandle(HANDLE sp, HANDLE src, HANDLE tp, LPHANDLE dst, DWORD acc, BOOL inh, DWORD opt)
{
    (void)acc; (void)inh;
    struct proc *to = tp == GetCurrentProcess() ? cur : proc_of(tp);
    if (!to || (sp != GetCurrentProcess() && !proc_of(sp))) {
        SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    HANDLE n;
    if (src == GetCurrentProcess() || src == PSEUDO_THREAD) {
        /* a real handle for the pseudo one */
        if (src == PSEUDO_THREAD) {
            struct thread *me = k32_self();
            n = h_new(H_THREAD, (u16)(me - threads + 1));
            if (n != INVALID_HANDLE_VALUE)
                me->refs++;
        } else {
            n = h_new(H_PROC, cur == procs ? 0 : (u16)(cur - procs + 1));
            if (n != INVALID_HANDLE_VALUE && cur != procs)
                cur->refs++;
        }
        if (n == INVALID_HANDLE_VALUE)
            n = NULL;
    } else {
        n = h_dup(src, to);
    }
    if (!n) {
        SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (dst)
        *dst = n;
    if (opt & DUPLICATE_CLOSE_SOURCE)
        CloseHandle(src);
    return TRUE;
}

EXPORT VOID WINAPI ReinitializeCriticalSection(LPCRITICAL_SECTION cs) { InitializeCriticalSection(cs); }
EXPORT VOID WINAPI UninitializeCriticalSection(LPCRITICAL_SECTION cs) { DeleteCriticalSection(cs); }
/* Windows 9x: lets other processes use the section. Ours live where the
 * program put them; a section in shared memory works across processes
 * as it is (the owner is a thread id). */
EXPORT VOID WINAPI MakeCriticalSectionGlobal(LPCRITICAL_SECTION cs) { (void)cs; }

/* k32_self when FS is not a TEB selector. A 16-bit display driver's USE32
 * code (ATI's Radeon driver, on the flat selectors its VxD allocated) calls
 * 32-bit DLLs and through them KERNEL32 with FS = its own flat data
 * selector; Windows 98's KERNEL32 serves those calls. The kernel's id of
 * the running thread (313h) finds ours. */
struct thread *k32_self_slow(void)
{
    u32 kid = 0;
    if (k32_have_vendor() && k32_vcall(W98RW_THREAD_CURRENT, &kid, NULL, NULL, NULL, NULL) == 0)
        for (u32 i = 0; i < threads_top; i++)
            if (threads[i].state == T_RUN && threads[i].kid == kid)
                return &threads[i];
    return threads_top ? &threads[0] : NULL;
}
