/* Win16 tasks: a 16-bit Windows program (an NE .EXE that is not a DLL)
 * run in a process of its own. KERNEL32's CreateProcess starts W16RUN.EXE
 * for it (w16/w16run.c), which calls W16_RunTask here: the module is
 * loaded like a DLL, gets a PSP and an environment, and its entry point
 * runs on its own stack (the automatic data segment) with the registers
 * a Windows 3.x/9x task starts with; its start-up code calls InitTask
 * (KERNEL.91), WaitEvent and InitApp, then WinMain. INT 21h AH=4Ch ends
 * the process. Windows 98 runs all tasks in one shared Win16 address
 * space; one task per process is our choice (no other task to share
 * with, hPrevInstance is always 0).
 * Specification: docs/cleanroom/win16-thunks.md section 8.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

/* W16HOST's data is shared by all processes: a task per process, found
 * by the process id (two can run at once: InstallShield's SETUP.EXE and
 * the _ISDEL.EXE it starts) */
#define NTASK 8
static struct task {
    DWORD pid;
    struct w16mod *m;
    u16 inst, psp, env, show;
    u16 stack, sp0;
} tasks[NTASK];
static int task_next;

/* has the process ended (its handle signaled, or no such process)? */
static int ended(DWORD pid)
{
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!p)
        return 1;
    int gone = WaitForSingleObject(p, 0) == WAIT_OBJECT_0;
    CloseHandle(p);
    return gone;
}

static void sel_drop(u16 sel)
{
    void *b = sel ? (void *)w16_sel_base(sel) : NULL;
    if (sel)
        w16_sel_free(sel);
    mem_free(b);
}

/* A task usually ends its process from INT 21h AH=4Ch, so what it had is
 * freed when the next one starts */
static void sweep(void)
{
    for (int i = 0; i < NTASK; i++)
        if (tasks[i].m && ended(tasks[i].pid)) {
            w16_unload_task(tasks[i].m);
            sel_drop(tasks[i].env);
            sel_drop(tasks[i].psp);
            memset(&tasks[i], 0, sizeof tasks[i]);
        }
}

static struct task *mine(void)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < NTASK; i++)
        if (tasks[i].m && tasks[i].pid == pid)
            return &tasks[i];
    return NULL;
}

/* the slot for a new task of this process: its old one, a free one, or
 * (all taken, by processes that may have ended) the oldest */
static struct task *task_slot(void)
{
    struct task *t = mine();
    for (int i = 0; !t && i < NTASK; i++)
        if (!tasks[i].m)
            t = &tasks[i];
    if (!t) {
        t = &tasks[task_next];
        task_next = (task_next + 1) % NTASK;
    }
    return t;
}

static u16 ne16(struct w16mod *m, u32 off) { const u8 *p = m->image + m->ne + off; return (u16)(p[0] | p[1] << 8); }

int w16_task_running(void) { return mine() != NULL; }
struct w16mod *w16_task_mod(void) { struct task *t = mine(); return t ? t->m : NULL; }
u16 w16_task_env(void) { struct task *t = mine(); return t ? t->env : 0; }

/* the environment as DOS keeps it: NAME=value strings, an empty one,
 * the word 1 and the program's path */
static u16 make_env(const char *path)
{
    char *e = GetEnvironmentStringsA();
    u32 n = 0;
    if (e)
        while (e[n] || e[n + 1])
            n++;
    u32 pl = strlen(path);
    if (n + pl + 8 > 0x8000)
        n = 0;
    u8 *b = mem_alloc(n + pl + 8);
    if (!b)
        return 0;
    if (n)
        memcpy(b, e, n + 1);
    else
        b[0] = 0;
    u32 at = n ? n + 1 : 1;
    b[at++] = 0;
    b[at++] = 1;
    b[at++] = 0;
    memcpy(b + at, path, pl + 1);
    if (e)
        FreeEnvironmentStringsA(e);
    return w16_sel_new((u32)b, at + pl, 0);
}

static u16 make_psp(const char *tail, u16 env)
{
    u8 *p = mem_alloc(256);
    if (!p)
        return 0;
    memset(p, 0, 256);
    p[0] = 0xCD;                        /* INT 20h */
    p[1] = 0x20;
    p[0x2C] = (u8)env;
    p[0x2D] = (u8)(env >> 8);
    u32 n = strlen(tail);
    if (n > 125)
        n = 125;
    /* the tail without a leading blank and ended by a 0: lpCmdLine is
     * ES:BX as it is, and C start-up code takes it as a C string (our
     * choice; the length byte at 80h still counts it as DOS does) */
    memcpy(p + 0x81, tail, n);
    p[0x81 + n] = 0;
    p[0x80] = (u8)n;
    return w16_sel_new((u32)p, 255, 0);
}

/* InitTask (register based): AX = 1, BX = offset of the command line in
 * the PSP, CX = stack size, DX = nCmdShow, SI = hPrevInstance, DI =
 * hInstance, ES = PSP; the stack fields of the instance data (offsets
 * 0Ah top, 0Ch minimum, 0Eh bottom) are filled in */
u32 InitTask16(struct w16frame *f)
{
    struct task *t = mine();
    if (!t) {
        w16_log("InitTask outside a task (process %x, thread %x)", GetCurrentProcessId(), GetCurrentThreadId());
        return 0;
    }
    u8 *ds = (u8 *)w16_sel_base(t->inst);
    u16 top = (u16)(t->sp0 > t->stack ? t->sp0 - t->stack : 0x10);
    *(u16 *)(ds + 0x0A) = top;
    *(u16 *)(ds + 0x0C) = (u16)f->esp;
    *(u16 *)(ds + 0x0E) = t->sp0;
    f->ebx = (f->ebx & 0xFFFF0000u) | 0x81;
    f->ecx = (f->ecx & 0xFFFF0000u) | t->stack;
    f->esi &= 0xFFFF0000u;
    f->edi = (f->edi & 0xFFFF0000u) | t->inst;
    f->es = t->psp;
    return (u32)t->show << 16 | 1;
}

/* the program at path, its command tail and nCmdShow: the task's exit
 * code, or -1 if it could not start */
EXPORT int WINAPI W16_RunTask(const char *path, const char *tail, int show)
{
    extern int w16_host_init(void);
    if (w16_host_init())
        return -1;
    /* one program at a time: loading fills the shared module table */
    w16_lock();
    sweep();
    struct w16mod *m = w16_load_task(path);
    if (!m) {
        w16_log("%s: did not load", path);
        w16_unlock();
        return -1;
    }
    if (m->flags & 0x8000) {
        w16_log("%s: a DLL, not a program", path);
        w16_unlock();
        return -1;
    }
    u16 ip = ne16(m, 0x14), cs = ne16(m, 0x16), sp = ne16(m, 0x18), ss = ne16(m, 0x1A);
    if (!cs || cs > m->nseg || !m->autods || !ss || ss > m->nseg) {
        w16_log("%s: no entry point or stack", path);
        w16_unload_task(m);
        w16_unlock();
        return -1;
    }
    struct w16seg *sg = &m->seg[ss - 1];
    if (!sp)
        sp = (u16)(sg->size >= 0x10000 ? 0xFFFE : sg->size & ~1u);
    struct task *t = task_slot();
    if (t->m && t->pid != GetCurrentProcessId())
        w16_log("task %s: the task of process %x is replaced", m->name, t->pid);
    t->pid = GetCurrentProcessId();
    t->m = m;
    w16_unlock();
    t->inst = m->seg[m->autods - 1].sel;
    t->env = make_env(path);
    t->psp = make_psp(tail ? tail : "", t->env);
    t->show = (u16)(show ? show : SW_SHOWNORMAL);
    t->stack = ne16(m, 0x12);
    t->sp0 = sp;
    if (w16_trace)
        w16_log("task %s: entry %x:%x, stack %x:%x (%x bytes), PSP %x", m->name, cs, ip, ss, sp, t->stack,
                t->psp);
    struct w16regs r;
    memset(&r, 0, sizeof r);
    r.ebx = t->stack;
    r.ecx = ne16(m, 0x10);
    r.edi = t->inst;
    r.ds = t->inst;
    r.es = t->psp;
    u32 code = w16_start_task(SEGPTR(m->seg[cs - 1].sel, ip), &r, sg->sel, sp);
    w16_log("task %s: the entry point returned %x", m->name, code);
    return (int)code;
}
